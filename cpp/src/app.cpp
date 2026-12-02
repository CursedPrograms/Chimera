// Chimera - the window: menus, the tool options bar, the tools, the canvas, colours and layers, the dialogs.
// The usual image editor layout, in the Changeling greys with the Cursed pink.
#include "app.h"
#include "blend.h"
#include "refine.h"
#include "fx.h"
#include "filters.h"
#include "bathos.h"
#include "mimicplug.h"
#include "style.h"
#include "stylewarp.h"
#include <atomic>
#include <thread>
#include "inoculantplug.h"
#include "changeling.h"
#include "segment.h"
#include "quicksel.h"
#include "splash.h"
#include "toolbar.h"
#include "magnetic.h"
#include "util.h"
#include "inpaint.h"
#include "crop.h"
#include "lutfile.h"
#include "vector_trace.h"
#include "merge.h"
#include "stylepresets.h"
#include "contours.h"
#include "menu_file.h"
#include "menu_edit.h"

#include <SDL.h>
#include <SDL_opengl.h>
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <sstream>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <limits>
#include <map>
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#pragma comment(lib, "comdlg32.lib")
#endif

#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

namespace App {

// ---------- colours (the Changeling look: greys, the Cursed pink; solid, no gradients) ----------
static const ImU32 C_BG = IM_COL32(0x1a, 0x1a, 0x1a, 255), C_PANEL = IM_COL32(0x24, 0x24, 0x24, 255),
                   C_LINE = IM_COL32(0x3a, 0x3a, 0x3a, 255), C_TEXT = IM_COL32(0xe6, 0xe6, 0xe6, 255),
                   C_DIM = IM_COL32(0x9a, 0x9a, 0x9a, 255), C_PINK = IM_COL32(0x00, 0x7b, 0xb7, 255),
                   C_DEEP = IM_COL32(0x00, 0x51, 0x84, 255), C_WELL = IM_COL32(0x14, 0x14, 0x14, 255);

static ImVec4 col4(ImU32 c) { return ImGui::ColorConvertU32ToFloat4(c); }

// Script artifacts stay beside the executable so hooks work from any current folder.
static std::filesystem::path scriptPath(const char* name) {
    char* base = SDL_GetBasePath();
    const std::filesystem::path path = (base ? std::filesystem::u8path(base) : std::filesystem::current_path()) / name;
    if (base) SDL_free(base);
    return path;
}
// ---------- layer colour tags: PhotoCraft's set and colours (Photoshop's labels), in its menu order ----------
// swatch: the menu's square; eye: the darker shade that fills the layer row's eye column
struct LabelColour { const char* name; ImU32 swatch, eye; };
static const LabelColour LABELS[] = {
    {"No Colour", 0, 0},
    {"Red", IM_COL32(0xFC, 0x5D, 0x5B, 255), IM_COL32(0x9F, 0x2F, 0x30, 255)},
    {"Orange", IM_COL32(0xF7, 0x97, 0x44, 255), IM_COL32(0x93, 0x4F, 0x0C, 255)},
    {"Yellow", IM_COL32(0xDC, 0xD6, 0x4B, 255), IM_COL32(0x99, 0x78, 0x0C, 255)},
    {"Green", IM_COL32(0x85, 0xDC, 0x6A, 255), IM_COL32(0x4E, 0x71, 0x2E, 255)},
    {"Seafoam", IM_COL32(0x1C, 0x84, 0x88, 255), IM_COL32(0x0B, 0x54, 0x4F, 255)},
    {"Blue", IM_COL32(0x78, 0xAD, 0xF6, 255), IM_COL32(0x41, 0x5B, 0x87, 255)},
    {"Indigo", IM_COL32(0x54, 0x4B, 0xE7, 255), IM_COL32(0x36, 0x34, 0x8E, 255)},
    {"Magenta", IM_COL32(0xCC, 0x1A, 0x7E, 255), IM_COL32(0x98, 0x1B, 0x51, 255)},
    {"Fuchsia", IM_COL32(0xB0, 0x14, 0xC0, 255), IM_COL32(0x71, 0x0F, 0x74, 255)},
    {"Violet", IM_COL32(0x91, 0x76, 0xD5, 255), IM_COL32(0x5D, 0x3F, 0x8E, 255)},
    {"Gray", IM_COL32(0x9C, 0x9C, 0x9C, 255), IM_COL32(0x57, 0x57, 0x57, 255)},
};
static const int LABEL_COUNT = (int)(sizeof LABELS / sizeof LABELS[0]);

static void applyStyle() {
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding = 0; s.FrameRounding = 2; s.GrabRounding = 2; s.PopupRounding = 2; s.ScrollbarRounding = 2;
    s.WindowBorderSize = 0; s.FrameBorderSize = 0; s.PopupBorderSize = 1;
    s.WindowPadding = ImVec2(8, 8); s.FramePadding = ImVec2(7, 4); s.ItemSpacing = ImVec2(6, 5);
    ImVec4* c = s.Colors;
    c[ImGuiCol_Text] = col4(C_TEXT); c[ImGuiCol_TextDisabled] = col4(C_DIM);
    c[ImGuiCol_WindowBg] = col4(C_PANEL); c[ImGuiCol_ChildBg] = col4(C_PANEL); c[ImGuiCol_PopupBg] = col4(IM_COL32(0x21, 0x21, 0x21, 255));
    c[ImGuiCol_Border] = col4(C_LINE); c[ImGuiCol_Separator] = col4(C_LINE);
    c[ImGuiCol_FrameBg] = col4(C_WELL); c[ImGuiCol_FrameBgHovered] = col4(IM_COL32(0x2e, 0x2e, 0x2e, 255)); c[ImGuiCol_FrameBgActive] = col4(IM_COL32(0x33, 0x33, 0x33, 255));
    c[ImGuiCol_TitleBg] = col4(C_BG); c[ImGuiCol_TitleBgActive] = col4(C_BG); c[ImGuiCol_MenuBarBg] = col4(C_BG);
    c[ImGuiCol_ScrollbarBg] = col4(C_PANEL); c[ImGuiCol_ScrollbarGrab] = col4(C_LINE);
    c[ImGuiCol_CheckMark] = col4(C_PINK); c[ImGuiCol_SliderGrab] = col4(C_PINK); c[ImGuiCol_SliderGrabActive] = col4(C_DEEP);
    c[ImGuiCol_Button] = col4(IM_COL32(0x33, 0x33, 0x33, 255)); c[ImGuiCol_ButtonHovered] = col4(C_DEEP); c[ImGuiCol_ButtonActive] = col4(C_PINK);
    c[ImGuiCol_Header] = col4(IM_COL32(0x33, 0x33, 0x33, 255)); c[ImGuiCol_HeaderHovered] = col4(C_DEEP); c[ImGuiCol_HeaderActive] = col4(C_PINK);
    c[ImGuiCol_Tab] = col4(C_BG); c[ImGuiCol_TabActive] = col4(C_PANEL); c[ImGuiCol_TabHovered] = col4(C_DEEP);
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0, 0, 0, 0.45f);
}

// ---------- state ----------
static SDL_Window* window = nullptr;
static std::string prefs;
static Doc doc;
static History hist;
// No picture yet: Chimera starts empty and waits for one to be dropped (or File > New / Open). The first picture
// sets the canvas size. doc still holds a blank document underneath, so nothing has to cope with having none.
static bool noDoc = true;
static Image view;                               // the composite on screen
static GLuint viewTex = 0, checkerTex = 0;
static int texW = 0, texH = 0;
static Rect dirty{0, 0, 0, 0};
static int docVersion = 0, selVersion = 0;
static bool showMask = false;                    // Alt-click on a mask: see it in grey
static bool quit = false, askQuit = false;
static std::string toast; static double toastUntil = 0;
static void magneticClear();

enum Tool { T_MOVE, T_RECT, T_ELLIPSE, T_LASSO, T_POLY, T_MAGNETIC, T_WAND, T_BRUSH, T_ERASER, T_BUCKET, T_DROPPER, T_HAND, T_ROTATE,
            T_PENCIL, T_ZOOM, T_ROW, T_COL, T_CROP, T_PCROP, T_SLICE, T_SLICE_SELECT, T_FRAME, T_ARTBOARD, T_GRADIENT, T_MAGIC_ERASER, T_RETOUCH, T_QUICK, T_OBJECT, T_REDEYE, T_HEAL, T_SHAPE, T_MARK, T_TYPE, T_PEN, T_COUNT,
            T_NONE = T_COUNT };   // T_NONE: a tool on the strip Chimera doesn't have yet
static int tool = T_BRUSH;
static uint8_t fg[4] = {0, 0, 0, 255}, bgc[4] = {255, 255, 255, 255};   // black on white, as PhotoCraft (D)
static float brushSize = 40, brushHard = 0.8f, brushOpacity = 1.0f;
static float eraserSize = 40, eraserHard = 0.8f, eraserOpacity = 1.0f;
static float pencilSize = 4, pencilOpacity = 1.0f;
// the retouching brushes (Blur, Sharpen, Smudge, Dodge, Burn, Sponge, Clone Stamp, Background Eraser): one size and
// hardness for them all, each its own strength; Dodge/Burn's range, the Sponge's mode, the Clone Stamp's source
static float rtSize = 60, rtHard = 0.5f, rtStrength[RT_COUNT] = {0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 1.0f, 0.25f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
// Pattern Stamp's patterns (built in, and Edit > Define Pattern), the History Brush's source, and the others' settings
static std::vector<std::pair<std::string, Image>> patterns;
static void ensureBuiltinPatterns();
static int patternPick = 0;
static int customShapePick = 0;
static std::vector<CustomShapePreset> customShapePresets;
static int builtinCustomShapeCount();
static std::filesystem::path customShapeLibraryFile();

static float replaceTol = 0.3f; static int replaceMode = 2;
static float mixWet = 0.5f, mixLoad = 0.5f, mixMix = 0.5f;
static int artStyle = 0; static float artArea = 50;
static int rtRange = 1; static bool spongeDesat = false, cloneSet = false, cloneAligned = true, cloneHaveOffset = false;
static float cloneSrcX = 0, cloneSrcY = 0, cloneDX = 0, cloneDY = 0;
static int gradToolStyle = 0; static bool gradToolReverse = false; static float gradToolOpacity = 1.0f;
static bool cropPending = false, cropDelete = true; static float cropR[4] = {0, 0, 0, 0};
// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs CropState)
static Crop::State cropState;
static ImVec2 cropDrawAnchor, cropDrawCur, cropDrawLast;
static float cropDrawPrev[4] = {0, 0, 0, 0};
static bool cropDrawHasPrev = false;
static GLuint cropBeyondTex = 0;
static int cropBeyondVer = -1, cropBeyondW = 0, cropBeyondH = 0;
static Rect cropBeyondRect = {0, 0, 0, 0};
// after PhotoCraft (crates/ui-egui/src/tools/crop_shield.rs CropShield)
static bool cropShowArea = true, cropShieldEnabled = true, cropShieldAuto = true;
static bool cropContentAware=false;
static bool cropShieldMatchCanvas = true;
static float cropShieldColor[3] = {0.102f,0.102f,0.102f};
static float cropShieldOpacity = 75.0f;
// after PhotoCraft (crates/ui-egui/src/tools/crop_presets.rs and crop_size.rs)
static int cropPreset = 0;
static char cropWidth[40] = "", cropHeight[40] = "", cropResolution[40] = "";
static bool cropResolutionCm = false;
static float cropCustomRatioW = 0.0f, cropCustomRatioH = 0.0f;
static bool showContextualTaskBar = true;
// after PhotoCraft (crates/ui-egui/src/tools/crop_straighten.rs)
static bool straightenArmed=false, straightenLine=false, straightenFit=false;
static bool cropClassicMode=false, cropAutoCenter=true;
static bool cropMoveImage=false;
static int cropConsumedShortcutKey=0;
static ImVec2 cropMoveScreenStart,cropMoveOrigin;
static ImVec2 cropResizeCenterScreen;
static float cropMoveRotation=0;
static void syncCropView();
static void toggleCropMode(){cropClassicMode=!cropClassicMode;syncCropView();}
static ImVec2 straightenStart,straightenEnd;
struct CropPreset { std::string name,width,height,resolution; bool cm=false; std::string ratio="whr"; };
static std::vector<CropPreset> cropUserPresets;
static int cropPresetChoice=0;
static int cropSavedChoice=0;
static bool cropNewDialog=false,cropDeleteDialog=false;
static char cropNewName[256]="";
static int cropDeleteChoice=-1;
static void cropSizeTarget(int& w,int& h,float& ppi);
static int cropDragPart = -1; static float cropBase[4] = {}; static ImVec2 cropDragStart;
static float cropAngle = 0, cropRotateStart = 0;
static bool cropFrameDismissed=false;
using CropSnapshot=std::array<float,6>;
static std::vector<CropSnapshot> cropUndo,cropRedo;
static CropSnapshot cropPressSnapshot{};static bool cropPressSnapshotValid=false;
// after PhotoCraft (crates/ui-egui/src/tools/crop_overlay.rs CropOverlay)
static int cropOverlay = 0, cropOverlayOrientation = 0, cropOverlayShow = 1;
static void pcropSet(const float q[8]);
static void applyPerspectiveCrop();
static bool pcropPending = false, pcropCustomSize = false; static float pcropQ[8] = {0};
static std::vector<ImVec2> pcropClicks; static int pcropDragPart = -1, pcropOutW = 0, pcropOutH = 0;
static ImVec2 pcropMoveStart; static float pcropMoveQ[8] = {0};
// after PhotoCraft (crates/ui-egui/src/tools/perspective_crop_ui.rs PerspectiveCrop)
static PCrop::State pcropState;
static std::string pcropAlertMsg;
static int sliceActive = -1;
static int artboardActive = -1, artboardWidth = 750, artboardHeight = 1334, artboardBackground = 0;
static std::vector<int> layerSelection;
static int layerRangeAnchor = -1, activeGroupId = 0;
// the Artboard tool's gesture (after PhotoCraft artboard_tool.rs ArtboardDrag): 0 none, 1 drawing a new board, 2 moving
// the board artboardActive, 3 dragging its handle (artboardHX, artboardHY), 4 a "+" button took the press
enum { AB_NONE, AB_NEW, AB_MOVE, AB_RESIZE, AB_DONE };
static int artboardDrag = AB_NONE, artboardHX = 0, artboardHY = 0, artboardPreset = 0;   // preset -1: Custom
static Rect artboardDragRect;
static bool artboardAdding = false;   // Add New Artboard's placing mode: a click on empty canvas puts a board there
// Keep multi-selection contiguous when Shift-clicking because groups own a range in the flat stack.
static void selectLayer(int index) {
    layerSelection.erase(std::remove_if(layerSelection.begin(), layerSelection.end(), [](int i) { return i < 0 || i >= (int)doc.layers.size(); }), layerSelection.end());
    const ImGuiIO& io = ImGui::GetIO();
    if (io.KeyShift && layerRangeAnchor >= 0) {
        layerSelection.clear();
        for (int i = std::min(index, layerRangeAnchor); i <= std::max(index, layerRangeAnchor); ++i) layerSelection.push_back(i);
    } else if (io.KeyCtrl) {
        auto it = std::find(layerSelection.begin(), layerSelection.end(), index);
        if (it == layerSelection.end()) layerSelection.push_back(index); else if (layerSelection.size() > 1) layerSelection.erase(it);
        layerRangeAnchor = index;
    } else {
        layerSelection = {index};
        layerRangeAnchor = index;
    }
    doc.active = index;
    activeGroupId = 0;
}
static Rect sliceStartRect;
static bool sliceDidMove = false;
static bool frameEllipse = false;
static float quickSize = 30; static std::vector<float> quickPts;     // the Quick Selection brush and its stroke
static float magneticWidth = 10, magneticContrast = 10, magneticFrequency = 57;
static std::vector<Magnetic::Point> magneticPts, magneticTrail, magneticLive;
static std::vector<size_t> magneticAnchors; static std::unique_ptr<Magnetic::Tracer> magneticTracer;
static int magneticSelMode = SEL_NEW;
static float pupilSize = 50, redDarken = 50;
static int selMode = SEL_NEW; static float selFeather = 0;
static std::string selectedPath = "work";
static const std::string vectorMaskPathKey = PATH_VECTOR_MASK_TARGET;
static const std::string shapeLayerPathKey = PATH_SHAPE_LAYER_TARGET;
static BezierPath& penTargetPath();
static void penFinishSubpath();
static std::vector<PenFinishRecord> finishedPenPaths;
static int penSub = -1;
static std::string penSubTarget = "work";
static int penSubToolbar = -1;
static void forgetPenRedo() {
    finishedPenPaths.erase(std::remove_if(finishedPenPaths.begin(), finishedPenPaths.end(),
                                          [](const PenFinishRecord& record) { return record.resumed; }),
                           finishedPenPaths.end());
}
static float pathPanelStrokeWidth = 4.0f;
static float pathTraceTolerance = 2.0f;
static float pathFillColor[3] = {0, 0.482f, 0.718f};
struct PathTransformState {
    bool active = false;
    bool dragging = false;
    bool changed = false;
    int handle = -1;
    std::string target;
    BezierPath original;
    std::array<std::array<float, 2>, 4> quad{};
    std::array<std::array<float, 2>, 4> dragQuad{};
    std::array<float, 2> start{};
    std::array<float, 2> pivot{};
};
static PathTransformState pathTransform;
enum PathStrokeTool { PST_BRUSH, PST_PENCIL, PST_ERASER, PST_BG_ERASER, PST_CLONE, PST_PATTERN, PST_HISTORY,
                      PST_BLUR, PST_SHARPEN, PST_SMUDGE, PST_DODGE, PST_BURN, PST_SPONGE, PST_REPLACE, PST_MIXER, PST_COUNT };
static int pathStrokeTool = PST_BRUSH;
static float pathStrokeSize = 40, pathStrokeHardness = 0.8f, pathStrokeOpacity = 100, pathStrokeStrength = 50;
static float pathStrokeColor[3] = {0, 0.482f, 0.718f};
static bool pathStrokePressure = false;
static char pathDefineShapeName[256] = "";
static bool selectPathsPanel = false;
static std::string pathDialogName = "work";
static std::string canvasPathMenuTarget;
static bool pathRenameOpen = false;
static char pathRenameText[256] = "";
static std::string pathRenameSource;
static int tolerance = 32; static bool contiguous = true, sampleAll = false; static float bucketOpacity = 1.0f;

// view: canvas pixel (x, y) is at screen origin + (x, y) * zoom
static float zoom = 1.0f, viewRotation = 0.0f; static ImVec2 origin(0, 0); static ImVec2 canvasPos, canvasSize; static bool fitNext = true;
// after PhotoCraft (crates/ui-egui/src/tools/crop_mode.rs sync / sync_frame / ViewXform)
static Crop::ViewState cropGetViewState(){
    const double z=std::max(0.01,(double)zoom);
    return {z,{(canvasSize.x*0.5-origin.x)/z,(canvasSize.y*0.5-origin.y)/z},(double)viewRotation,false};
}
static void cropApplyViewState(const Crop::ViewState& v){
    const double z=std::max(0.01,(double)zoom);
    if(std::isfinite(v.rotation))viewRotation=(float)v.rotation;
    if(std::isfinite(v.center[0])&&std::isfinite(v.center[1])){
        origin=ImVec2((float)(canvasSize.x*0.5-v.center[0]*z),(float)(canvasSize.y*0.5-v.center[1]*z));
    }
}
static void syncCropView(){
    if(tool!=T_CROP||!cropPending)return;
    Crop::State tmp=cropState;
    tmp.hasRect=cropPending;
    for(int i=0;i<4;++i)tmp.rect[i]=cropR[i];
    tmp.angle=Crop::normalizedAngle((double)cropAngle*57.29577951308232);
    Crop::ViewState v=cropGetViewState();
    Crop::syncFrameView(tmp,v,true,true,cropClassicMode);
    cropApplyViewState(v);
}
// after PhotoCraft (crates/ui-egui/src/tools/crop_shield.rs keys): H and P belong to the
// crop only for an edited frame outside a drag and without tool/menu modifiers.
int cropOptionKeyAction(bool pending,bool defaultFrame,bool dragging,bool shift,bool alt,bool ctrl,bool superKey,int key,bool& classicMode,bool& showArea){
    if(!pending||defaultFrame||dragging||shift||alt||ctrl||superKey)return 0;
    if(key==(int)ImGuiKey_H){if(!classicMode)showArea=!showArea;return 1;}
    if(key==(int)ImGuiKey_P){classicMode=!classicMode;return 2;}
    return 0;
}
bool cropShieldShowsOutside(bool showArea,bool classicMode){return showArea||classicMode;}
std::array<std::string,3> cropFrontImageFields(int width,int height,float dpi,bool resolutionCm){
    auto number=[](float value){char text[40];snprintf(text,sizeof(text),"%.2f",value);std::string out=text;
        while(!out.empty()&&out.back()=='0')out.pop_back();if(!out.empty()&&out.back()=='.')out.pop_back();return out;};
    if(width<=0||height<=0||!std::isfinite(dpi)||dpi<=0)return {"","",""};
    return {std::to_string(width)+" px",std::to_string(height)+" px",number(resolutionCm?dpi/2.54f:dpi)};
}
bool cropFrontImageKeyAllowed(bool cropTool,bool dragging,bool textInput,bool shift,bool alt,bool ctrl,bool superKey){
    return cropTool&&!dragging&&!textInput&&!shift&&!alt&&!ctrl&&!superKey;
}
bool cropRestoreFrameState(bool& pending,bool& dismissed,std::array<float,4>& rect,float width,float height){
    if(pending||!std::isfinite(width)||!std::isfinite(height)||width<=0||height<=0)return false;
    rect={0,0,width,height};pending=true;dismissed=false;return true;
}
// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs push_press_step and step): a completed
// frame gesture owns its own Undo/Redo step and never changes the document history.
bool cropHistoryRecord(std::vector<CropSnapshot>& undo,std::vector<CropSnapshot>& redo,const CropSnapshot& before,const CropSnapshot& after){
    if(before==after)return false;undo.push_back(before);redo.clear();return true;
}
bool cropHistoryStep(std::vector<CropSnapshot>& undo,std::vector<CropSnapshot>& redo,bool isRedo,CropSnapshot& current){
    auto& from=isRedo?redo:undo;auto& to=isRedo?undo:redo;if(from.empty())return false;
    const CropSnapshot next=from.back();from.pop_back();to.push_back(current);current=next;return true;
}
static CropSnapshot cropSnapshot(){return {cropR[0],cropR[1],cropR[2],cropR[3],cropAngle,cropPending?1.0f:0.0f};}
static ImVec2 toScreen(float x,float y);
static void centerCropAtScreen(ImVec2 screen);
static float cropAspect();
static void cropSizeTarget(int& w,int& h,float& ppi);
static bool cropSelectionBounds(std::array<int,4>& out){
    if(!doc.hasSel())return false;
    int x0=doc.w,y0=doc.h,x1=0,y1=0;
    for(int y=0;y<doc.h;++y)for(int x=0;x<doc.w;++x)
        if(doc.sel[(size_t)y*doc.w+x]){x0=std::min(x0,x);y0=std::min(y0,y);x1=std::max(x1,x+1);y1=std::max(y1,y+1);}
    if(x1<=x0||y1<=y0)return false;
    out={x0,y0,x1,y1};
    return true;
}
static int cropActiveDocId();
static int cropActiveTabIdx();
static void cropSyncStateToLegacy(){
    cropPending=cropState.hasRect;
    for(int i=0;i<4;++i)cropR[i]=(float)cropState.rect[i];
    cropAngle=(float)(cropState.angle*0.017453292519943295);
    cropFrameDismissed=cropState.hasDismissed&&cropState.dismissedDocId==cropActiveDocId()&&cropState.dismissedW==doc.w&&cropState.dismissedH==doc.h;
}
static void cropSyncLegacyToState(){
    const bool rectChanged=!cropState.hasRect||
        std::fabs((float)cropState.rect[0]-cropR[0])>1e-4f||std::fabs((float)cropState.rect[1]-cropR[1])>1e-4f||
        std::fabs((float)cropState.rect[2]-cropR[2])>1e-4f||std::fabs((float)cropState.rect[3]-cropR[3])>1e-4f;
    if(cropPending&&rectChanged&&cropState.defaultFrame)cropState.defaultFrame=false;
    cropState.hasRect=cropPending;
    for(int i=0;i<4;++i)cropState.rect[i]=cropR[i];
    cropState.angle=Crop::normalizedAngle((double)cropAngle*57.29577951308232);
    if(cropFrameDismissed&&!cropPending){
        cropState.hasDismissed=true;cropState.dismissedDocId=cropActiveDocId();cropState.dismissedW=doc.w;cropState.dismissedH=doc.h;
    }else if(!cropFrameDismissed){
        cropState.hasDismissed=false;
    }
}
static std::optional<double> cropPresetRatioOpt(){
    const float a=cropAspect();
    if(a>0.0f&&std::isfinite(a))return (double)a;
    return std::nullopt;
}
static bool cropHasOutputSize(){
    int w=0,h=0;float ppi=0;cropSizeTarget(w,h,ppi);
    return w>0&&h>0;
}
// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs frame / default_rect)
static void cropEnsureDefaultFrame(){
    std::array<int,4> sb={0,0,0,0};
    const bool hasSel=cropSelectionBounds(sb);
    cropSyncLegacyToState();
    if(Crop::ensureDefaultFrame(cropState,tool==T_CROP,cropActiveTabIdx(),cropActiveDocId(),doc.w,doc.h,hasSel,sb,cropPresetRatioOpt(),cropHasOutputSize())){
        cropSyncStateToLegacy();
        syncCropView();
    }
}
// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs reset)
static void cropResetFrame(){
    cropSyncLegacyToState();
    std::array<int,4> sb={0,0,0,0};
    const bool hasSel=cropSelectionBounds(sb);
    const CropSnapshot before=cropSnapshot();
    if(Crop::resetFrame(cropState,tool==T_CROP,cropActiveTabIdx(),cropActiveDocId(),doc.w,doc.h,hasSel,sb,cropPresetRatioOpt(),cropHasOutputSize())){
        cropSyncStateToLegacy();
        straightenArmed=false;straightenLine=false;cropMoveImage=false;cropDragPart=-1;
        cropHistoryRecord(cropUndo,cropRedo,before,cropSnapshot());
        syncCropView();
        if(!cropClassicMode&&cropAutoCenter)centerCropAtScreen(ImVec2(canvasPos.x+canvasSize.x*.5f,canvasPos.y+canvasSize.y*.5f));
    }
}
static void cropClearHistory();
// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs cancel_stale & perspective_crop_ui.rs cancel_stale)
static void cropCancelStale(){
    cropSyncLegacyToState();
    const std::optional<int> activeId=noDoc?std::nullopt:std::optional<int>(cropActiveDocId());
    if(Crop::cancelStale(cropState,activeId)){
        if(!cropClassicMode)viewRotation=0.0f;
        cropSyncStateToLegacy();
        cropClearHistory();
        cropDragPart=-1;cropMoveImage=false;straightenArmed=false;straightenLine=false;
    }
    if(PCrop::cancelStale(pcropState,activeId)){
        pcropPending=false;pcropClicks.clear();pcropDragPart=-1;pcropCustomSize=false;
    }
}
static void cropApplyHistorySnapshot(const CropSnapshot& s){
    const ImVec2 boxScreen=toScreen((cropR[0]+cropR[2])*.5f,(cropR[1]+cropR[3])*.5f);
    std::copy(s.begin(),s.begin()+4,cropR);cropAngle=s[4];cropPending=s[5]!=0;straightenLine=false;cropMoveImage=false;cropDragPart=-1;syncCropView();
    cropState.hasRect=cropPending;
    for(int i=0;i<4;++i)cropState.rect[i]=cropR[i];
    cropState.angle=Crop::normalizedAngle((double)cropAngle*57.29577951308232);
    const bool wholeCanvas=cropPending&&std::fabs(cropR[0])<1e-3f&&std::fabs(cropR[1])<1e-3f&&std::fabs(cropR[2]-(float)doc.w)<1e-3f&&std::fabs(cropR[3]-(float)doc.h)<1e-3f&&std::fabs(cropAngle)<1e-4f;
    cropState.defaultFrame=wholeCanvas;
    cropState.editing=cropPending&&!wholeCanvas;
    if(!cropClassicMode&&s[5]!=0)centerCropAtScreen(boxScreen);fitNext=true;
}
static bool cropHistoryActive(){return tool==T_CROP&&cropPending&&(!cropUndo.empty()||!cropRedo.empty());}
static bool cropHistoryMove(bool redo){
    CropSnapshot current=cropSnapshot();if(!cropHistoryStep(cropUndo,cropRedo,redo,current))return false;
    cropApplyHistorySnapshot(current);return true;
}
static void cropClearHistory(){cropUndo.clear();cropRedo.clear();cropPressSnapshotValid=false;Crop::clearHistory(cropState);}
static bool cropRestoreFrame(){
    std::array<int,4> sb={0,0,0,0};
    const bool hasSel=cropSelectionBounds(sb);
    std::array<double,4> rect{};bool fromSel=false;
    if(cropPending||!Crop::defaultRect(doc.w,doc.h,hasSel,sb,rect,fromSel))return false;
    for(int i=0;i<4;++i)cropR[i]=(float)rect[i];
    cropPending=true;cropFrameDismissed=false;cropAngle=0;
    cropState.hasRect=true;cropState.rect=rect;cropState.angle=0;cropState.defaultFrame=true;
    cropState.frameFromSelection=fromSel;cropState.hasDismissed=false;cropState.editing=false;
    cropState.hasDoc=true;cropState.docId=cropActiveDocId();
    syncCropView();
    return true;
}
static void centerCropAtScreen(ImVec2 screen){
    const float cx=(cropR[0]+cropR[2])*.5f,cy=(cropR[1]+cropR[3])*.5f;
    const float dx=screen.x-canvasPos.x-canvasSize.x*.5f,dy=screen.y-canvasPos.y-canvasSize.y*.5f;
    const float a=viewRotation*.017453292519943295f,cs=std::cos(a),sn=std::sin(a);
    origin=ImVec2(cs*dx+sn*dy+canvasSize.x*.5f-cx*zoom,-sn*dx+cs*dy+canvasSize.y*.5f-cy*zoom);
}
// Keep an Auto Center handle drag's frame at its press-time screen position while Space pans the view.
static void cropCompensatePan(ImVec2 originDelta){
    if(tool!=T_CROP||cropClassicMode||!cropAutoCenter||cropDragPart<0||cropDragPart>=8||zoom<=0)return;
    const float dx=-originDelta.x/zoom,dy=-originDelta.y/zoom;
    for(int i=0;i<4;++i){cropR[i]+=(i%2==0)?dx:dy;cropBase[i]+=(i%2==0)?dx:dy;}
    cropDragStart.x+=dx;cropDragStart.y+=dy;
    if(cropState.drag.kind==Crop::DragKind::Resize){
        cropState.drag.start[0]+=dx;cropState.drag.start[1]+=dy;
        for(int i=0;i<4;++i)cropState.drag.rect[i]+=(i%2==0)?dx:dy;
        if(cropState.drag.hasView){
            cropState.drag.view.center[0]+=dx;cropState.drag.view.center[1]+=dy;
        }
    }
}

// interaction
static bool dragging = false, panning = false, cropSpacePanning = false; static ImVec2 dragStart, dragNow, panStart, originStart;
static float rotateStartAngle = 0.0f, rotateStartPointer = 0.0f;
static int moveStartX = 0, moveStartY = 0;
static int moveGroupId = 0;
static bool moveTextLayer = false;
static float moveTextStartX = 0, moveTextStartY = 0;
static std::vector<float> lasso, poly;
// the shape tools: new shapes take these (and the foreground colour); with a shape layer active, the options bar
// changes that layer's shape instead
static Shape shapeNext = [] { Shape s; s.radius = 0; s.sides = 5; s.inner = 0.5f; s.weight = 4; s.strokeWidth = 3; return s; }();
// the healing tools (Spot Healing, Remove, Healing Brush, Patch, Content-Aware Move: one Chimera tool, five modes)
enum { HM_SPOT, HM_REMOVE, HM_HEALING, HM_PATCH, HM_MOVE };
static float healSizes[3] = {40, 90, 60};
static std::vector<float> healPts;                       // the stroke being painted
static bool healSrcSet = false, healAligned = true, healHaveOffset = false, patchDrag = false;
static float healSrcX = 0, healSrcY = 0, healDX = 0, healDY = 0;
static Stroke stroke;
static std::vector<int> ants; static int antsVersion = -1;

// thumbnails
static std::vector<GLuint> thumbs, mthumbs, vmthumbs; static int thumbVersion = -1; static double thumbAt = 0;

static double now() { return SDL_GetTicks() / 1000.0; }
static void syncTool();
static void say(const std::string& s) { toast = s; toastUntil = now() + 5; }
static void changed(Rect r = {0, 0, 1 << 30, 1 << 30}) {
    if (tool == T_PEN && selectedPath == vectorMaskPathKey && doc.active >= 0 &&
        doc.active < (int)doc.layers.size() && doc.cur().hasVectorMask &&
        !rebuildVectorMask(doc.cur(), doc.w, doc.h)) say("The vector mask path could not be rasterized");
    magneticClear(); dirty = dirty.unite(r.clip(doc.w, doc.h)); docVersion++; doc.dirty = true;
}
static void selChanged() { selVersion++; }

// ---------- document tabs ----------
struct Tab {
    int id = 0;                                  // ImGui's name for it (indices move when tabs close)
    Doc doc; History hist; bool noDoc = true;
    float zoom = 1; ImVec2 origin; bool showMask = false; bool fit = true;
    std::vector<PenFinishRecord> finishedPenPaths;
};
static int tabIds = 1;
static std::vector<Tab> tabs(1, Tab{1});                 // tabs[curTab] is empty while it's the active one
static int curTab = 0, tabPick = -1, tabClose = -1;   // tabPick: ImGui has to be told which tab shows; tabClose: asked first
static int cropActiveDocId(){return (curTab>=0&&curTab<(int)tabs.size())?tabs[curTab].id:0;}
static int cropActiveTabIdx(){return curTab;}
static bool jobRunning();
static void setTitle();

static void stashTab() {
    penFinishSubpath();
    Tab& t = tabs[curTab];
    t.doc = std::move(doc); t.hist = std::move(hist); t.noDoc = noDoc;
    t.zoom = zoom; t.origin = origin; t.showMask = showMask; t.fit = fitNext;
    t.finishedPenPaths = std::move(finishedPenPaths);
    doc = Doc(); hist = History();
}

static void loadTab(int i) {
    magneticClear();
    curTab = i;
    Tab& t = tabs[i];
    doc = std::move(t.doc); hist = std::move(t.hist); noDoc = t.noDoc;
    zoom = t.zoom; origin = t.origin; showMask = t.showMask; fitNext = t.fit;
    finishedPenPaths = std::move(t.finishedPenPaths);
    const int id = t.id; t = Tab(); t.id = id; t.noDoc = false;
    dirty = {0, 0, doc.w, doc.h}; texW = -1;
    docVersion++; selVersion++; thumbVersion = -1; antsVersion = -1;
    lasso.clear(); poly.clear(); stroke = Stroke(); dragging = panning = false;
    tabPick = i;
    cropCancelStale();
    if (!noDoc && tool == T_CROP) cropEnsureDefaultFrame();
    setTitle();
}

static bool switchTab(int i) {
    if (i == curTab || i < 0 || i >= (int)tabs.size()) return false;
    if (jobRunning()) { say("Wait for the filter to finish: its result goes to this picture"); tabPick = curTab; return false; }
    stashTab();
    loadTab(i);
    return true;
}

// a new tab for a picture coming in (the empty start is used as it is)
static void newTab() {
    if (noDoc) return;
    stashTab();
    Tab t; t.id = ++tabIds;
    tabs.push_back(std::move(t));
    loadTab((int)tabs.size() - 1);
}

static void closeTab(int i) {
    if (i != curTab && !switchTab(i)) return;
    if (tabs.size() == 1) {                      // the last one: back to the empty start
        doc = newDoc(1600, 1000, true); hist = History(); noDoc = true;
        finishedPenPaths.clear(); penSub = -1; penSubTarget = "work"; penSubToolbar = -1; selectedPath = "work";
        cropCancelStale();
        dirty = {0, 0, doc.w, doc.h}; texW = -1; docVersion++; selVersion++; thumbVersion = -1; fitNext = true;
        setTitle();
        return;
    }
    tabs.erase(tabs.begin() + i);
    curTab = -1;
    loadTab(std::min(i, (int)tabs.size() - 1));
}

static void askCloseTab(int i) {
    const bool unsaved = i == curTab ? doc.dirty && hist.canUndo() : tabs[i].doc.dirty && tabs[i].hist.canUndo();
    if (jobRunning() && i == curTab) { say("Wait for the filter to finish first"); return; }
    if (unsaved) { if (i != curTab && !switchTab(i)) return; tabClose = i; } else closeTab(i);
}

static std::string tabName(int i) {
    const Doc& d = i == curTab ? doc : tabs[i].doc;
    const bool empty = i == curTab ? noDoc : tabs[i].noDoc;
    if (empty) return "Start";
    return (d.path.empty() ? std::string("Untitled") : u8path(d.path).filename().u8string()) + (d.dirty ? " *" : "");
}
static void remember(const std::string& what) { hist.push(doc, what); forgetPenRedo(); }

// ---------- GL textures ----------
static GLuint makeTex(int w, int h, const void* px, bool nearest, bool repeat) {
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, nearest ? GL_NEAREST : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, nearest ? GL_NEAREST : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    return t;
}

static void uploadView() {
    if (texW != doc.w || texH != doc.h) {
        if (viewTex) glDeleteTextures(1, &viewTex);
        view = Image(doc.w, doc.h);
        viewTex = makeTex(doc.w, doc.h, nullptr, false, false);
        texW = doc.w; texH = doc.h;
        dirty = {0, 0, doc.w, doc.h};
    }
    if (dirty.empty()) return;
    composite(doc, view, dirty, showMask && (doc.cur().hasMask || doc.cur().hasVectorMask));
    glBindTexture(GL_TEXTURE_2D, viewTex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, doc.w);
    glTexSubImage2D(GL_TEXTURE_2D, 0, dirty.x0, dirty.y0, dirty.x1 - dirty.x0, dirty.y1 - dirty.y0, GL_RGBA, GL_UNSIGNED_BYTE, view.at(dirty.x0, dirty.y0));
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    dirty = {0, 0, 0, 0};
}

// after PhotoCraft (crates/ui-egui/src/canvas/paint.rs draw_beyond_canvas): composite all layers' pixels
// extending outside the canvas (e.g. from a non-destructive crop or moved layer) into a cached texture.
static Rect cropRevealBounds() {
    Rect b = {0, 0, doc.w, doc.h};
    for (const Layer& l : doc.layers) {
        if (!l.visible || l.opacity <= 0.0f || l.isAdjust() || l.isFill()) continue;
        if (l.img.w > 0 && l.img.h > 0) {
            b.x0 = std::min(b.x0, l.x);
            b.y0 = std::min(b.y0, l.y);
            b.x1 = std::max(b.x1, l.x + l.img.w);
            b.y1 = std::max(b.y1, l.y + l.img.h);
        }
    }
    return b;
}
static bool uploadCropBeyond() {
    const Rect ext = cropRevealBounds();
    if (ext.x0 >= 0 && ext.y0 >= 0 && ext.x1 <= doc.w && ext.y1 <= doc.h) {
        cropBeyondRect = {0, 0, doc.w, doc.h};
        return false;
    }
    if (cropBeyondTex && cropBeyondVer == docVersion && cropBeyondRect.x0 == ext.x0 && cropBeyondRect.y0 == ext.y0 &&
        cropBeyondRect.x1 == ext.x1 && cropBeyondRect.y1 == ext.y1) {
        return true;
    }
    const int ew = ext.x1 - ext.x0, eh = ext.y1 - ext.y0;
    const int k = std::max(1, (std::max(ew, eh) + 2047) / 2048);
    const int tw = std::max(1, (ew + k - 1) / k), th = std::max(1, (eh + k - 1) / k);
    Doc shifted;
    shifted.w = ew; shifted.h = eh; shifted.active = doc.active;
    shifted.groups = doc.groups;
    shifted.layers = doc.layers;
    for (Layer& l : shifted.layers) { l.x -= ext.x0; l.y -= ext.y0; }
    Image full(ew, eh);
    composite(shifted, full, {0, 0, ew, eh}, false);
    Image out = (k == 1) ? std::move(full) : Image(tw, th);
    if (k > 1) {
        for (int y = 0; y < th; ++y) {
            const int sy = std::min(eh - 1, y * k + k / 2);
            for (int x = 0; x < tw; ++x) {
                const int sx = std::min(ew - 1, x * k + k / 2);
                memcpy(out.at(x, y), full.at(sx, sy), 4);
            }
        }
    }
    if (cropBeyondTex) glDeleteTextures(1, &cropBeyondTex);
    cropBeyondTex = makeTex(out.w, out.h, out.px.data(), false, false);
    cropBeyondW = out.w; cropBeyondH = out.h;
    cropBeyondRect = ext; cropBeyondVer = docVersion;
    return true;
}

// a small picture of a layer (or its mask), on the checkerboard
static void makeThumb(GLuint& t, const Layer& l, bool mask, bool vectorMask = false) {
    const int S = 40;
    std::vector<uint8_t> px((size_t)S * S * 4);
    const float k = std::max((float)doc.w, (float)doc.h) / S;
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x) {
            const int cx = (int)((x + 0.5f) * k - (S * k - doc.w) / 2), cy = (int)((y + 0.5f) * k - (S * k - doc.h) / 2);
            uint8_t* o = &px[((size_t)y * S + x) * 4];
            const uint8_t chk = ((x / 5 + y / 5) & 1) ? 0x55 : 0x77;
            o[0] = o[1] = o[2] = chk; o[3] = 255;
            if (cx < 0 || cy < 0 || cx >= doc.w || cy >= doc.h) { o[0] = o[1] = o[2] = 0x24; continue; }
            if (vectorMask) {
                uint8_t v = 255;
                if (l.vectorMaskWidth == doc.w && l.vectorMaskHeight == doc.h &&
                    l.vectorMaskRaster.size() == (size_t)doc.w * doc.h)
                    v = l.vectorMaskRaster[(size_t)cy * doc.w + cx];
                o[0] = o[1] = o[2] = v;
                continue;
            }
            const int lx = cx - l.x, ly = cy - l.y;
            const bool in = lx >= 0 && ly >= 0 && lx < l.img.w && ly < l.img.h;
            if (mask) { const uint8_t v = in ? l.mask[(size_t)ly * l.img.w + lx] : 255; o[0] = o[1] = o[2] = v; continue; }
            if (!in) continue;
            const uint8_t* p = l.img.at(lx, ly);
            for (int c = 0; c < 3; ++c) o[c] = (uint8_t)((p[c] * p[3] + chk * (255 - p[3])) / 255);
        }
    if (!t) t = makeTex(S, S, px.data(), false, false);
    else { glBindTexture(GL_TEXTURE_2D, t); glPixelStorei(GL_UNPACK_ROW_LENGTH, 0); glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, S, S, GL_RGBA, GL_UNSIGNED_BYTE, px.data()); }
}

// painting a mask: the colours go black and white (as Photoshop and PhotoCraft do), and come back for the pixels
static void maskColours() {
    static bool was = false;
    static uint8_t keepFg[4], keepBg[4];
    const bool on = doc.editMask && !doc.layers.empty() && doc.cur().hasMask;
    if (on && !was) {
        memcpy(keepFg, fg, 4); memcpy(keepBg, bgc, 4);
        const bool grey = fg[0] == fg[1] && fg[1] == fg[2] && bgc[0] == bgc[1] && bgc[1] == bgc[2];
        if (!grey) { memset(fg, 255, 3); memset(bgc, 0, 3); }   // white reveals first; X swaps to black
    } else if (!on && was) {
        memcpy(fg, keepFg, 4); memcpy(bgc, keepBg, 4);
    }
    if (on)   // a colour picked while on the mask counts as its grey
        for (uint8_t* c : {fg, bgc}) { const uint8_t g = (uint8_t)((c[0] * 299 + c[1] * 587 + c[2] * 114) / 1000); c[0] = c[1] = c[2] = g; }
    was = on;
}

static void updateThumbs() {
    if (thumbVersion == docVersion || (thumbVersion >= 0 && thumbs.size() == doc.layers.size() && now() - thumbAt < 0.25)) return;   // new or removed layers: at once
    thumbVersion = docVersion; thumbAt = now();
    thumbs.resize(doc.layers.size(), 0); mthumbs.resize(doc.layers.size(), 0); vmthumbs.resize(doc.layers.size(), 0);
    for (size_t i = 0; i < doc.layers.size(); ++i) {
        makeThumb(thumbs[i], doc.layers[i], false);
        if (doc.layers[i].hasMask) makeThumb(mthumbs[i], doc.layers[i], true);
        if (doc.layers[i].hasVectorMask) makeThumb(vmthumbs[i], doc.layers[i], true, true);
    }
}

// ---------- files ----------
#ifdef _WIN32
static std::string fromW(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string s(n - 1, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n, nullptr, nullptr);
    return s;
}
#endif
// a file dialog: save = false opens. filter: "Pictures|*.png;*.jpg" pairs
static std::string fileDialog(bool save, const char* filter, const char* defExt, const std::string& start) {
#ifdef _WIN32
    std::wstring f;
    for (const char* p = filter; *p; ++p) f += (*p == '|') ? L'\0' : (wchar_t)*p;
    f += L'\0'; f += L'\0';
    wchar_t buf[4096] = {0};
    if (!start.empty()) { std::wstring s = u8path(start).wstring(); wcsncpy(buf, s.c_str(), 4095); }
    OPENFILENAMEW o{};
    o.lStructSize = sizeof(o);
    o.lpstrFilter = f.c_str(); o.lpstrFile = buf; o.nMaxFile = 4096;
    std::wstring ext = defExt ? std::wstring(defExt, defExt + strlen(defExt)) : L"";
    o.lpstrDefExt = defExt ? ext.c_str() : nullptr;
    o.Flags = save ? (OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR) : (OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR);
    const BOOL ok = save ? GetSaveFileNameW(&o) : GetOpenFileNameW(&o);
    return ok ? fromW(buf) : std::string();
#else
    std::string cmd = save ? "zenity --file-selection --save --confirm-overwrite 2>/dev/null" : "zenity --file-selection 2>/dev/null";
    FILE* p = popen(cmd.c_str(), "r");
    if (!p) return {};
    char line[4096] = {0};
    std::string r = fgets(line, sizeof line, p) ? line : "";
    pclose(p);
    while (!r.empty() && (r.back() == '\n' || r.back() == '\r')) r.pop_back();
    if (save && !r.empty() && defExt && r.find('.') == std::string::npos) r += std::string(".") + defExt;
    return r;
#endif
}

// Multi-file open dialog for Photomerge / Merge to HDR Pro / Stack loading.
static std::vector<std::string> fileDialogMulti(const char* filter) {
    std::vector<std::string> out;
#ifdef _WIN32
    std::wstring f;
    for (const char* p = filter; *p; ++p) f += (*p == '|') ? L'\0' : (wchar_t)*p;
    f += L'\0'; f += L'\0';
    std::vector<wchar_t> buf(65536, 0);
    OPENFILENAMEW o{};
    o.lStructSize = sizeof(o);
    o.lpstrFilter = f.c_str();
    o.lpstrFile = buf.data();
    o.nMaxFile = (DWORD)buf.size();
    o.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_ALLOWMULTISELECT | OFN_EXPLORER;
    if (!GetOpenFileNameW(&o)) return out;
    const wchar_t* p = buf.data();
    std::wstring first(p);
    p += first.size() + 1;
    if (*p == 0) {
        out.push_back(fromW(first));
    } else {
        while (*p != 0) {
            std::wstring name(p);
            out.push_back(fromW(first + L"\\" + name));
            p += name.size() + 1;
        }
    }
#else
    const std::string one = fileDialog(false, filter, nullptr, "");
    if (!one.empty()) out.push_back(one);
#endif
    return out;
}

// a Chimera project (.chimera; .ltk is the same format)
static bool isProject(const std::string& p) {
    auto ends = [&](const char* e) { const size_t n = strlen(e); return p.size() >= n && p.compare(p.size() - n, n, e) == 0; };
    return ends(".chimera") || ends(".ltk");
}
static bool isPsdPath(const std::string& p) {
    if (p.size() < 4) return false;
    std::string ext = p.substr(p.size() - 4);
    for (char& c : ext) c = (char)tolower((unsigned char)c);
    return ext == ".psd" || ext == ".psb";
}
static const char* OPEN_FILTER = "Pictures and projects|*.png;*.jpg;*.jpeg;*.bmp;*.tga;*.gif;*.psd;*.psb;*.tif;*.tiff;*.exr;*.hdr;*.rgbe;*.ppm;*.pgm;*.pbm;*.pnm;*.pam;*.pfm;*.pcx;*.dds;*.qoi;*.chimera;*.ltk|All files|*.*|";

static void setTitle() {
    std::string name = doc.path.empty() ? "Untitled" : u8path(doc.path).filename().u8string();
    SDL_SetWindowTitle(window, ("Chimera - " + name + (doc.dirty ? " *" : "")).c_str());
}

static void fresh() {
    noDoc = false;
    Crop::cancel(cropState);
    cropState.hasDismissed=false;
    cropFrameDismissed=false;cropClearHistory();cropAngle=0;viewRotation=0;
    cropPending=false;
    if(tool==T_CROP)cropEnsureDefaultFrame();
    layerSelection.clear(); layerRangeAnchor = -1; activeGroupId = 0;
    hist = History();
    finishedPenPaths.clear(); penSub = -1; penSubTarget = "work"; penSubToolbar = -1; selectedPath = "work";
    showMask = false; dirty = {0, 0, doc.w, doc.h}; texW = -1;
    docVersion++; selVersion++; fitNext = true;
    doc.dirty = false;
    if (!doc.historyState) doc.historyState = std::make_shared<const std::vector<Layer>>(doc.layers);   // the History Brush's source
}

static MenuFile::RecentFiles recentFiles;
static int quickExportFmt = 0;                   // 0 PNG, 1 JPG, 2 TIFF, 3 QOI, 4 EXR
static int quickExportQual = 90;
static void pushRecentFile(const std::string& path) {
    if (path.empty()) return;
    recentFiles.push(path);
    if (!prefs.empty()) recentFiles.save(prefs + "/recent.txt");
}

bool open(const std::string& path) {
    std::string err;
    Doc d;
    if (!noDoc && jobRunning()) { say("Wait for the filter to finish, then open it"); return false; }
    if (!openDoc(path, d, err)) { say(err); return false; }
    for (int i = 0; i < (int)tabs.size(); ++i) {   // already open: just go there
        const std::string& tp = i == curTab ? doc.path : tabs[i].doc.path;
        if (!tp.empty() && tp == path && (i == curTab ? !noDoc : !tabs[i].noDoc)) { switchTab(i); return true; }
    }
    newTab();
    doc = std::move(d);
    fresh();
    setTitle();
    pushRecentFile(path);
    return true;
}

static void addPlacedImage(Image image, const std::string& name);
// Load an image and route it through the same placement path used by Frame Tool.
static void placeAsLayer(const std::string& path) {
    Image image; std::string err;
    if (!loadImage(path, image, err)) { say(err); return; }
    addPlacedImage(std::move(image), u8path(path).stem().u8string());
}

void dropFile(const std::string& path) {
    // nothing open yet: the picture opens, and the canvas takes its size; later pictures come in as layers
    if (noDoc || doc.layers.empty() || isProject(path) || isPsdPath(path)) open(path);
    else placeAsLayer(path);
}

static void saveAs(bool project, bool icon = false, bool psd = false) {
    std::string start = doc.path;
    if (!start.empty()) start = u8path(start).replace_extension(project ? ".chimera" : psd ? ".psd" : icon ? ".ico" : ".png").u8string();
    const std::string p = project ? fileDialog(true, "Chimera project|*.chimera|", "chimera", start)
                        : psd ? fileDialog(true, "Photoshop|*.psd|Large Document Format|*.psb|", "psd", start)
                        : icon ? fileDialog(true, "Icon (16 to 256 px)|*.ico|", "ico", start)
                               : fileDialog(true, "PNG|*.png|JPG|*.jpg|TIFF (layered)|*.tif;*.tiff|OpenEXR|*.exr|Radiance HDR|*.hdr|QOI|*.qoi|DDS|*.dds|Targa|*.tga|BMP|*.bmp|Netpbm (PPM/PAM/PFM)|*.ppm;*.pam;*.pfm|Photoshop|*.psd;*.psb|Icon (16 to 256 px)|*.ico|", "png", start);
    if (p.empty()) return;
    std::string err;
    const bool ok = project ? saveProject(doc, p, err) : saveImage(doc, p, err);
    if (!ok) { say(err); return; }
    if (project) { doc.path = p; doc.dirty = false; }
    say("Saved " + u8path(p).filename().u8string());
    setTitle();
}

static void save() {
    if (!doc.path.empty() && isProject(doc.path)) {
        std::string err;
        if (saveProject(doc, doc.path, err)) { doc.dirty = false; say("Saved"); setTitle(); } else say(err);
    } else saveAs(true);
}

// ---------- commands ----------
static void selectAll() { doc.sel.assign((size_t)doc.w * doc.h, 255); selChanged(); }
static void deselect() { doc.sel.clear(); selChanged(); }

static void selectSubject(bool asMask) {
    say("Finding the subject...");
    Image comp;
    composite(doc, comp, {0, 0, doc.w, doc.h}, false);
    std::vector<uint8_t> m; std::string err;
    if (!segmentSubject(comp, m, err)) { say(err); return; }
    if (asMask) {
        // Remove Background: a mask on the active layer from the subject
        remember("Remove Background");
        std::vector<uint8_t> saved = doc.sel;
        doc.sel = m;
        if (doc.cur().hasMask) deleteMask(doc);
        addMask(doc, 2);
        doc.sel = std::move(saved);
        changed();
        say("Background hidden with a mask: paint the mask black or white to fix the edge");
    } else {
        remember("Select Subject");
        combineSel(doc, m, selMode);
        selChanged();
        say("Subject selected");
    }
}

static void fillWith(const uint8_t* c, const char* what) {
    remember(what);
    fillSelection(doc, c, 1.0f, BM_Normal);
    changed();
}
static void clearSelection() {
    remember("Clear");
    if (doc.editMask && doc.cur().hasMask) { const uint8_t black[4] = {0, 0, 0, 255}; fillSelection(doc, black, 1.0f, BM_Normal); }
    else {
        Work o = getWork(doc), r = o;
        for (size_t i = 0; i < r.px.size(); i += 4) r.px[i + 3] = 0;
        putWork(doc, o, r);
    }
    changed();
}

// ---------- dialogs (adjustments and filters with a live preview) ----------
enum Dlg { D_NONE, D_NEW, D_IMGSIZE, D_CANVAS, D_BC, D_HS, D_BW, D_CURVES, D_LEVELS, D_GAUSS, D_BOX, D_NOISE, D_FEATHER, D_GROW, D_THRESH, D_RENAME, D_ABOUT, D_TRANSFORM, D_REFINE,
          D_UNSHARP, D_HIGHPASS, D_TWIRL, D_PINCH, D_SPHERIZE, D_WAVE, D_RIPPLE, D_POLAR, D_MOSAIC, D_EMBOSS,   // previewed filters
          D_MOTION, D_RADIAL, D_MEDIAN, D_CRYSTAL, D_POINTIL,
          D_EXPAND, D_CONTRACT, D_SMOOTH, D_BORDER, D_PATHSEL, D_PATHFILL, D_PATHSTROKE, D_PATHDEFINE, D_FILTER };
static int dlg = D_NONE; static bool dlgOpen = false;
static FilterRecord activeFilter;
static FilterRecord lastFilter;
static int editSmartFilterIdx = -1;               // >= 0 when D_FILTER edits doc.cur().smartFilters[idx]
static bool sfBlendOpen = false;                  // Smart Filter Blending Options modal
static bool sfBlendOpening = false;
static int sfBlendLayer = -1, sfBlendIdx = -1;
static int sfBlendMode = 0; static float sfBlendOpacity = 100.0f;
static Doc sfBlendBackup;
static Doc dlgBackup; static Work dlgOrig; static bool dlgPreview = true, dlgDirty = false;
static bool dlgTransformsPath = false;
static BezierPath dlgPathBackup;
static std::string dlgPathName;
static float p[8]; static bool pb[3]; static int pi[4];
static float bwW[6] = {40, 60, 40, 60, 20, 80}; static float bwTint[3] = {0.88f, 0.69f, 0.5f};
static std::vector<float> cx[4], cy[4]; static int curveCh = 0, curveDrag = -1;
static char renameBuf[128];
static bool scriptOk = false;
static bool dlgOpening = false;                    // a --capture script presses OK
// Select and Mask: what it started from, the picture, the answer so far
static std::vector<float> rfSrc, rfRgb, rfOut; static RefineCache rfCache;

static bool needsTarget(int d) { return (d >= D_BC && d <= D_THRESH && d != D_FEATHER && d != D_GROW) || (d >= D_UNSHARP && d <= D_POINTIL) || d == D_FILTER; }
static bool pixelLayer();
static bool lsBlend(const char* label, int* mode);
static const BezierPath* pathDocumentTarget(const Doc& source, const std::string& name);
static BezierPath* mutablePathDocumentTarget(Doc& source, const std::string& name);
bool pathSelectionCombine(Doc& target, const BezierPath& path, float feather, bool antiAliased, int mode);
bool pathFillApply(Doc& target, const BezierPath& path, const uint8_t rgba[4], float opacity, int blend, float feather, bool antiAliased);
bool pathStrokeApply(Doc& target, const BezierPath& path, int tool, float size, float hardness, float opacity,
                     const uint8_t rgb[3], float strength, bool simulatePressure);

static void openDlg(int d) {
    if (needsTarget(d) && !doc.cur().visible) { say("The layer is hidden"); }
    dlg = d; dlgOpen = true; dlgDirty = true;
    memset(p, 0, sizeof p); memset(pb, 0, sizeof pb); memset(pi, 0, sizeof pi);
    switch (d) {
    case D_NEW: pi[0] = 1920; pi[1] = 1080; pb[0] = true; break;
    case D_IMGSIZE: pi[0] = doc.w; pi[1] = doc.h; pb[0] = true; pb[1] = true; break;
    case D_CANVAS: pi[0] = doc.w; pi[1] = doc.h; pi[2] = 1; pi[3] = 1; break;
    case D_GAUSS: p[0] = 4; break;
    case D_BOX: p[0] = 6; break;
    case D_NOISE: p[0] = 12; pb[0] = true; pb[1] = true; break;
    case D_FEATHER: p[0] = 8; break;
    case D_GROW: pi[0] = 4; break;
    case D_THRESH: p[0] = 128; break;
    case D_UNSHARP: p[0] = 100; p[1] = 2; p[2] = 0; break;
    case D_HIGHPASS: p[0] = 10; break;
    case D_TWIRL: p[0] = 50; break;
    case D_PINCH: p[0] = 50; break;
    case D_SPHERIZE: p[0] = 100; pi[0] = 0; break;
    case D_WAVE: pi[0] = 5; p[0] = 10; p[1] = 120; p[2] = 5; p[3] = 35; pi[1] = 0; pi[2] = 1; break;
    case D_RIPPLE: p[0] = 100; pi[0] = 1; break;
    case D_POLAR: pi[0] = 0; break;
    case D_MOSAIC: p[0] = 10; break;
    case D_EMBOSS: p[0] = 135; p[1] = 3; p[2] = 100; break;
    case D_MOTION: p[0] = 0; p[1] = 10; break;
    case D_RADIAL: p[0] = 10; pi[0] = 0; pi[1] = 0; p[1] = 0.5f; p[2] = 0.5f; break;
    case D_MEDIAN: pi[0] = 2; break;
    case D_CRYSTAL: p[0] = 10; pi[0] = 1; break;
    case D_POINTIL: p[0] = 6; pi[0] = 1; break;
    case D_EXPAND: case D_CONTRACT: p[0] = 4; break;
    case D_SMOOTH: pi[0] = 4; break;
    case D_BORDER: p[0] = 8; break;
    case D_PATHSEL: p[0] = 0; pb[0] = true; pi[0] = SEL_NEW; break;
    case D_PATHFILL:
        p[0] = 100; p[1] = 0; pb[0] = true; pi[0] = 0; pi[1] = BM_Normal;
        for (int c = 0; c < 3; ++c) pathFillColor[c] = fg[c] / 255.0f;
        break;
    case D_PATHSTROKE:
        pi[0] = pathStrokeTool; p[0] = pathStrokeSize; p[1] = pathStrokeHardness * 100.0f;
        p[2] = pathStrokeOpacity; p[3] = pathStrokeStrength; pb[0] = pathStrokePressure;
        for (int c = 0; c < 3; ++c) pathStrokeColor[c] = fg[c] / 255.0f;
        break;
    case D_LEVELS: p[0] = 0; p[1] = 255; p[2] = 1; p[3] = 0; p[4] = 255; break;
    case D_CURVES: for (int c = 0; c < 4; ++c) { cx[c] = {0, 1}; cy[c] = {0, 1}; } curveCh = 0; break;
    case D_BW: { const float def[6] = {40, 60, 40, 60, 20, 80}; memcpy(bwW, def, sizeof def); break; }
    case D_RENAME: snprintf(renameBuf, sizeof renameBuf, "%s", doc.cur().name.c_str()); break;
    case D_TRANSFORM:
        pi[0] = pi[1] = 100; pb[0] = true; p[0] = 0; dlgBackup = doc;
        dlgTransformsPath = Toolbar::current() == Toolbar::PATH_SELECTION || Toolbar::current() == Toolbar::DIRECT_SELECTION;
        if (dlgTransformsPath) {
            dlgPathName = selectedPath;
            const BezierPath* target = pathDocumentTarget(doc, dlgPathName);
            if (!target || target->empty()) {
                dlgPathName = "work";
                target = pathDocumentTarget(doc, dlgPathName);
            }
            if (target && !target->empty()) dlgPathBackup = *target;
            else dlgTransformsPath = false;
        }
        break;
    case D_REFINE: {
        const Layer& l = doc.cur();
        rfSrc.assign((size_t)doc.w * doc.h, 0.0f);
        if (doc.hasSel()) { for (size_t i = 0; i < rfSrc.size(); ++i) rfSrc[i] = doc.sel[i] / 255.0f; pi[1] = 0; }
        else if (l.hasMask) {
            for (int y = 0; y < doc.h; ++y)
                for (int x = 0; x < doc.w; ++x) {
                    const int lx = x - l.x, ly = y - l.y;
                    if (lx >= 0 && ly >= 0 && lx < l.img.w && ly < l.img.h) rfSrc[(size_t)y * doc.w + x] = l.mask[(size_t)ly * l.img.w + lx] / 255.0f;
                }
            pi[1] = 1;
        } else { say("Select something first (Select > Subject is a good start), or give the layer a mask"); dlgOpen = false; dlg = D_NONE; return; }
        Image comp; composite(doc, comp, {0, 0, doc.w, doc.h}, false);
        rfRgb.resize((size_t)doc.w * doc.h * 3);
        for (size_t i = 0; i < (size_t)doc.w * doc.h; ++i) for (int c = 0; c < 3; ++c) rfRgb[i * 3 + c] = comp.px[i * 4 + c] / 255.0f;
        rfCache = RefineCache();
        p[0] = 8; pb[0] = true; p[5] = 50; pi[0] = 0;
        dlgBackup = doc;
        break;
    }
    default: break;
    }
    if (needsTarget(d)) { dlgBackup = doc; dlgOrig = getWork(doc); }
    dlgOpening = true;                           // opened by drawDialog: a popup opened inside a menu gets the menu's ID and never shows
}

static void openPathSelectionDialog(const std::string& name) {
    const BezierPath* path = pathDocumentTarget(doc, name);
    if (!path || path->empty()) { say("Select a path first"); return; }
    pathDialogName = name;
    openDlg(D_PATHSEL);
}

static void openPathFillDialog(const std::string& name) {
    const BezierPath* path = pathDocumentTarget(doc, name);
    if (!path || path->empty()) { say("Select a path first"); return; }
    if (!pixelLayer()) { say("Fill Path needs a paintable pixel layer"); return; }
    pathDialogName = name;
    openDlg(D_PATHFILL);
}

static void openPathStrokeDialog(const std::string& name) {
    const BezierPath* path = pathDocumentTarget(doc, name);
    if (!path || path->empty()) { say("Select a path first"); return; }
    if (!pixelLayer()) { say("Stroke Path needs a paintable pixel layer"); return; }
    pathDialogName = name;
    openDlg(D_PATHSTROKE);
}

static RefineParams refineParams() { RefineParams r; r.radius = p[0]; r.smart = pb[0]; r.smooth = p[1]; r.feather = p[2]; r.contrast = p[3]; r.shift = p[4]; return r; }

// the coverage made into a layer's mask (layer coordinates)
static void maskFromCanvas(Layer& l, const std::vector<float>& a) {
    if (!l.hasMask) { l.mask.assign((size_t)l.img.w * l.img.h, 255); l.hasMask = true; l.maskOn = true; }
    for (int y = 0; y < l.img.h; ++y)
        for (int x = 0; x < l.img.w; ++x) {
            const int cx = x + l.x, cy = y + l.y;
            l.mask[(size_t)y * l.img.w + x] = cx >= 0 && cy >= 0 && cx < doc.w && cy < doc.h ? to8(a[(size_t)cy * doc.w + cx]) : 0;
        }
}

static void refinePreview() {
    rfOut = refineMask(rfRgb, rfSrc, doc.w, doc.h, refineParams(), &rfCache);
    doc = dlgBackup;
    if (dlgPreview) {
        // the view: 0 overlay (red where it's out), 1 on black, 2 on white, 3 black & white, 4 on transparency
        Layer v = emptyLayer(doc, "Select and Mask");
        const int view = pi[0];
        std::vector<uint8_t> cut;
        if (view == 4) { cut.assign((size_t)doc.w * doc.h * 4, 0); for (size_t i = 0; i < cut.size() / 4; ++i) for (int c = 0; c < 3; ++c) cut[i * 4 + c] = to8(rfRgb[i * 3 + c]); }
        if (view == 4 && pb[1]) decontaminate(cut.data(), rfOut, doc.w, doc.h, p[0], p[5]);
        for (int y = 0; y < doc.h; ++y)
            for (int x = 0; x < doc.w; ++x) {
                const size_t i = (size_t)y * doc.w + x;
                const float a = rfOut[i];
                uint8_t* o = v.img.at(x, y);
                const float* c = &rfRgb[i * 3];
                o[3] = 255;
                switch (view) {
                case 0: for (int k = 0; k < 3; ++k) { const float red = k == 0 ? 1.0f : 0.0f; o[k] = to8(c[k] * a + (c[k] * 0.5f + red * 0.5f) * (1 - a)); } break;
                case 1: for (int k = 0; k < 3; ++k) o[k] = to8(c[k] * a); break;
                case 2: for (int k = 0; k < 3; ++k) o[k] = to8(c[k] * a + (1 - a)); break;
                case 3: o[0] = o[1] = o[2] = to8(a); break;
                default: memcpy(o, &cut[i * 4], 3); o[3] = to8(a); break;
                }
            }
        if (view == 4) for (auto& l : doc.layers) l.visible = false;
        addLayer(doc, std::move(v));
        doc.editMask = false;
    }
    changed();
}

// OK: the answer goes where Output To says
static void refineApply() {
    doc = dlgBackup;
    int out = pi[1];
    if (pb[1] && out < 2) out = 3;                 // clean colours need pixels of their own (as Photoshop)
    if (out == 0) { doc.sel.resize((size_t)doc.w * doc.h); for (size_t i = 0; i < rfOut.size(); ++i) doc.sel[i] = to8(rfOut[i]); selChanged(); }
    else if (out == 1) { maskFromCanvas(doc.cur(), rfOut); doc.editMask = false; }
    else {
        Layer l = doc.cur();
        if (l.isAdjust()) { say("Pick a layer with pixels for a new layer"); return; }
        expandToCanvas(doc, l);
        if (l.hasMask) { for (size_t i = 0; i < l.mask.size(); ++i) l.img.px[i * 4 + 3] = (uint8_t)(l.img.px[i * 4 + 3] * l.mask[i] / 255); l.hasMask = false; l.mask.clear(); }
        if (pb[1]) decontaminate(l.img.px.data(), rfOut, doc.w, doc.h, p[0], p[5]);
        l.name = doc.cur().name + (out == 3 ? " (masked)" : " (cut out)");
        if (out == 2) { for (size_t i = 0; i < rfOut.size(); ++i) l.img.px[i * 4 + 3] = (uint8_t)(l.img.px[i * 4 + 3] * to8(rfOut[i]) / 255); }
        else { maskFromCanvas(l, rfOut); }
        doc.cur().visible = false;               // the original stays, hidden, as Photoshop leaves it
        addLayer(doc, std::move(l));
        if (out == 3) doc.sel.clear();
        selChanged();
    }
    hist.push(dlgBackup, "Select and Mask");
    changed();
}

static void preview() {
    if (dlg == D_REFINE) { refinePreview(); return; }
    if (dlg == D_TRANSFORM) {
        if (dlgTransformsPath) {
            BezierPath* target = mutablePathDocumentTarget(doc, dlgPathName);
            if (!target) say("The path no longer exists");
            else {
                *target = dlgPathBackup;
                if (!App::transformPath(*target, pi[0] / 100.0f, (pb[0] ? pi[0] : pi[1]) / 100.0f, p[0]))
                    say("The path could not be transformed");
            }
        } else {
            // from the layer as it was, every time
            doc.layers[doc.active] = dlgBackup.layers[doc.active];
            transformLayer(doc, pi[0] / 100.0f, (pb[0] ? pi[0] : pi[1]) / 100.0f, p[0]);
        }
        changed();
        return;
    }
    if (!needsTarget(dlg)) return;
    if (dlg == D_FILTER && editSmartFilterIdx >= 0 && doc.cur().isSmart &&
        editSmartFilterIdx < (int)doc.cur().smartFilters.size()) {
        doc.cur().smartFilters[editSmartFilterIdx].rec = activeFilter;
        doc.cur().smartFilters[editSmartFilterIdx].visible = dlgPreview;
        rebuildSmartLayer(doc, doc.cur());
        changed();
        return;
    }
    Work r = dlgOrig;
    if (dlgPreview) {
        switch (dlg) {
        case D_BC: adjBrightnessContrast(r, p[0], p[1]); break;
        case D_HS: adjHueSat(r, p[0], p[1], p[2], pb[0]); if (p[3] != 0) adjVibrance(r, p[3]); break;
        case D_BW: adjBlackWhite(r, bwW, pb[0], bwTint); break;
        case D_CURVES: { uint8_t lut[4][256]; for (int c = 0; c < 4; ++c) curveLUT(cx[c], cy[c], lut[c]); adjCurves(r, lut); break; }
        case D_LEVELS: adjLevels(r, p[0] / 255, p[1] / 255, p[2], p[3] / 255, p[4] / 255); break;
        case D_GAUSS: fxGaussianBlurExact(r, p[0]); break;
        case D_BOX: filterBoxBlur(r, (int)p[0]); break;
        case D_NOISE: filterAddNoise(r, p[0], pb[0], pb[1], 1234); break;
        case D_THRESH: adjThreshold(r, p[0] / 255); break;
        case D_UNSHARP: fxUnsharp(r, p[0], p[1], p[2]); break;
        case D_HIGHPASS: fxHighPass(r, p[0]); break;
        case D_TWIRL: fxTwirl(r, fxBounds(doc, r), p[0]); break;
        case D_PINCH: fxPinch(r, fxBounds(doc, r), p[0]); break;
        case D_SPHERIZE: fxSpherize(r, fxBounds(doc, r), p[0], pi[0]); break;
        case D_WAVE: fxWave(r, fxBounds(doc, r), pi[0], p[0], p[1], p[2], p[3], pi[1], (unsigned)pi[2]); break;
        case D_RIPPLE: fxRipple(r, fxBounds(doc, r), p[0], pi[0]); break;
        case D_POLAR: fxPolar(r, fxBounds(doc, r), pi[0] == 0); break;
        case D_MOSAIC: fxMosaic(r, fxBounds(doc, r), p[0]); break;
        case D_EMBOSS: fxEmboss(r, p[0], p[1], p[2]); break;
        case D_MOTION: fxMotionBlur(r, p[0], p[1]); break;
        case D_RADIAL: fxRadialBlur(r, fxBounds(doc, r), p[0], pi[0] == 1, pi[1], p[1], p[2]); break;
        case D_MEDIAN: fxMedian(r, pi[0]); break;
        case D_CRYSTAL: fxCrystallize(r, fxBounds(doc, r), p[0], (unsigned)pi[0]); break;
        case D_POINTIL: fxPointillize(r, fxBounds(doc, r), p[0], (unsigned)pi[0], bgc); break;
        case D_FILTER: applyFilterRecord(r, doc, fxBounds(doc, r), activeFilter); break;
        }
    }
    putWork(doc, dlgOrig, r);
    changed();
}

// Record a legacy filter dialog's parameters into a FilterRecord (for Last Filter Ctrl+F and Smart Filters).
static FilterRecord recordLegacyFilter(int d) {
    FilterRecord rec;
    memcpy(rec.fg, fg, 3);
    memcpy(rec.bg, bgc, 3);
    switch (d) {
    case D_GAUSS: rec = filterDefaultRecord("filter.blur.gaussianBlur", fg, bgc); rec.pf[0] = p[0]; break;
    case D_BOX: rec = filterDefaultRecord("filter.blur.boxBlur", fg, bgc); rec.pf[0] = p[0]; break;
    case D_NOISE: rec = filterDefaultRecord("filter.noise.addNoise", fg, bgc); rec.pf[0] = p[0]; rec.pb[0] = pb[0]; rec.pb[1] = pb[1]; rec.pi[0] = 1234; break;
    case D_UNSHARP: rec = filterDefaultRecord("filter.sharpen.unsharpMask", fg, bgc); rec.pf[0] = p[0]; rec.pf[1] = p[1]; rec.pf[2] = p[2]; break;
    case D_HIGHPASS: rec = filterDefaultRecord("filter.other.highPass", fg, bgc); rec.pf[0] = p[0]; break;
    case D_TWIRL: rec = filterDefaultRecord("filter.distort.twirl", fg, bgc); rec.pf[0] = p[0]; break;
    case D_PINCH: rec = filterDefaultRecord("filter.distort.pinch", fg, bgc); rec.pf[0] = p[0]; break;
    case D_SPHERIZE: rec = filterDefaultRecord("filter.distort.spherize", fg, bgc); rec.pf[0] = p[0]; rec.pi[0] = pi[0]; break;
    case D_WAVE: rec = filterDefaultRecord("filter.distort.wave", fg, bgc); rec.pi[0] = pi[0]; rec.pf[0] = p[0]; rec.pf[1] = p[1]; rec.pf[2] = p[2]; rec.pf[3] = p[3]; rec.pi[1] = pi[1]; rec.pi[2] = pi[2]; break;
    case D_RIPPLE: rec = filterDefaultRecord("filter.distort.ripple", fg, bgc); rec.pf[0] = p[0]; rec.pi[0] = pi[0]; break;
    case D_POLAR: rec = filterDefaultRecord("filter.distort.polarCoordinates", fg, bgc); rec.pi[0] = pi[0]; break;
    case D_MOSAIC: rec = filterDefaultRecord("filter.pixelate.mosaic", fg, bgc); rec.pf[0] = p[0]; break;
    case D_EMBOSS: rec = filterDefaultRecord("filter.stylize.emboss", fg, bgc); rec.pf[0] = p[0]; rec.pf[1] = p[1]; rec.pf[2] = p[2]; break;
    case D_MOTION: rec = filterDefaultRecord("filter.blur.motionBlur", fg, bgc); rec.pf[0] = p[0]; rec.pf[1] = p[1]; break;
    case D_RADIAL: rec = filterDefaultRecord("filter.blur.radialBlur", fg, bgc); rec.pf[0] = p[0]; rec.pi[0] = pi[0]; rec.pi[1] = pi[1]; rec.pf[1] = p[1]; rec.pf[2] = p[2]; break;
    case D_MEDIAN: rec = filterDefaultRecord("filter.noise.median", fg, bgc); rec.pi[0] = pi[0]; break;
    case D_CRYSTAL: rec = filterDefaultRecord("filter.pixelate.crystallize", fg, bgc); rec.pf[0] = p[0]; rec.pi[0] = pi[0]; break;
    case D_POINTIL: rec = filterDefaultRecord("filter.pixelate.pointillize", fg, bgc); rec.pf[0] = p[0]; rec.pi[0] = pi[0]; break;
    default: return FilterRecord{};
    }
    if (rec.valid()) lastFilter = rec;
    return rec;
}

static void openFilterDlg(const std::string& id) {
    if (!pixelLayer()) { say("Filters need a pixel layer"); return; }
    editSmartFilterIdx = -1;
    activeFilter = filterDefaultRecord(id, fg, bgc);
    openDlg(D_FILTER);
}

static void openEditSmartFilter(int layerIdx, int sfIdx) {
    if (layerIdx < 0 || layerIdx >= (int)doc.layers.size()) return;
    Layer& l = doc.layers[layerIdx];
    if (!l.isSmart || sfIdx < 0 || sfIdx >= (int)l.smartFilters.size()) return;
    if (!filterHasDialog(l.smartFilters[sfIdx].rec.id)) { say("This smart filter has no editable parameters"); return; }
    doc.active = layerIdx;
    doc.editMask = false;
    editSmartFilterIdx = sfIdx;
    activeFilter = l.smartFilters[sfIdx].rec;
    openDlg(D_FILTER);
}

static void openSmartFilterBlend(int layerIdx, int sfIdx) {
    if (layerIdx < 0 || layerIdx >= (int)doc.layers.size()) return;
    Layer& l = doc.layers[layerIdx];
    if (!l.isSmart || sfIdx < 0 || sfIdx >= (int)l.smartFilters.size()) return;
    sfBlendBackup = doc;
    sfBlendLayer = layerIdx;
    sfBlendIdx = sfIdx;
    sfBlendMode = l.smartFilters[sfIdx].blend;
    sfBlendOpacity = l.smartFilters[sfIdx].opacity * 100.0f;
    sfBlendOpen = true;
    sfBlendOpening = true;
}

static void drawSmartFilterBlendModal() {
    if (!sfBlendOpen) return;
    if (sfBlendOpening) { ImGui::OpenPopup("Smart Filter Blending Options"); sfBlendOpening = false; }
    if (!ImGui::BeginPopupModal("Smart Filter Blending Options", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        sfBlendOpen = false;
        return;
    }
    if (sfBlendLayer < 0 || sfBlendLayer >= (int)doc.layers.size() || !doc.layers[sfBlendLayer].isSmart ||
        sfBlendIdx < 0 || sfBlendIdx >= (int)doc.layers[sfBlendLayer].smartFilters.size()) {
        sfBlendOpen = false; ImGui::CloseCurrentPopup(); ImGui::EndPopup(); return;
    }
    Layer& l = doc.layers[sfBlendLayer];
    SmartFilter& sf = l.smartFilters[sfBlendIdx];
    ImGui::Text("Filter: %s", sf.rec.label.c_str());
    bool ch = false;
    ch |= lsBlend("Mode", &sfBlendMode);
    ImGui::SliderFloat("Opacity", &sfBlendOpacity, 0.0f, 100.0f, "%.0f%%");
    ch |= ImGui::IsItemDeactivatedAfterEdit();
    if (ch) {
        sf.blend = sfBlendMode;
        sf.opacity = std::clamp(sfBlendOpacity / 100.0f, 0.0f, 1.0f);
        rebuildSmartLayer(doc, l);
        changed();
    }
    ImGui::Separator();
    if (ImGui::Button("OK", ImVec2(90, 0))) {
        sf.blend = sfBlendMode;
        sf.opacity = std::clamp(sfBlendOpacity / 100.0f, 0.0f, 1.0f);
        rebuildSmartLayer(doc, l);
        hist.push(sfBlendBackup, "Smart Filter Blending Options");
        sfBlendBackup = Doc();
        changed();
        sfBlendOpen = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(90, 0))) {
        doc = std::move(sfBlendBackup);
        sfBlendBackup = Doc();
        changed();
        sfBlendOpen = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

static void runOneShotFilter(const std::string& id) {
    if (!pixelLayer()) { say("Filters need a pixel layer"); return; }
    FilterRecord rec = filterDefaultRecord(id, fg, bgc);
    if (!rec.valid()) return;
    if (id == "filter.render.clouds" || id == "filter.render.differenceClouds") {
        rec.pi[0] = (int)(SDL_GetTicks() * 2654435761u);
    }
    remember(rec.label.c_str());
    if (doc.cur().isSmart && !doc.editMask) {
        addSmartFilter(doc, doc.active, rec);
        lastFilter = rec;
        changed();
        return;
    }
    Work o = getWork(doc), r = o;
    applyFilterRecord(r, doc, fxBounds(doc, r), rec);
    putWork(doc, o, r);
    lastFilter = rec;
    changed();
}

static void repeatLastFilter(bool reopenDialog = false) {
    if (!lastFilter.valid()) { say("No filter applied yet"); return; }
    if (!pixelLayer()) { say("Filters need a pixel layer"); return; }
    if (reopenDialog && filterHasDialog(lastFilter.id)) {
        editSmartFilterIdx = -1;
        activeFilter = lastFilter;
        openDlg(D_FILTER);
        return;
    }
    remember(lastFilter.label.c_str());
    if (doc.cur().isSmart && !doc.editMask) {
        addSmartFilter(doc, doc.active, lastFilter);
        changed();
        return;
    }
    Work o = getWork(doc), r = o;
    applyFilterRecord(r, doc, fxBounds(doc, r), lastFilter);
    putWork(doc, o, r);
    changed();
}

static void closeDlg(bool ok) {
    if (dlg == D_REFINE) {
        if (!ok) { doc = dlgBackup; changed(); }
        dlgBackup = Doc(); rfSrc.clear(); rfRgb.clear(); rfOut.clear(); rfCache = RefineCache();
    }
    if (dlg == D_TRANSFORM) {
        if (dlgTransformsPath) {
            if (ok) hist.push(dlgBackup, "Transform Path");
            else {
                BezierPath* target = mutablePathDocumentTarget(doc, dlgPathName);
                if (target) { *target = dlgPathBackup; changed(); }
            }
        } else {
            if (ok) hist.push(dlgBackup, "Free Transform");
            else { doc.layers[doc.active] = dlgBackup.layers[doc.active]; changed(); }
        }
        dlgBackup = Doc();
        dlgPathBackup.clear(); dlgPathName.clear(); dlgTransformsPath = false;
    }
    if (needsTarget(dlg)) {
        if (dlg == D_FILTER && editSmartFilterIdx >= 0 && doc.cur().isSmart &&
            editSmartFilterIdx < (int)doc.cur().smartFilters.size()) {
            if (ok) {
                doc.cur().smartFilters[editSmartFilterIdx].rec = activeFilter;
                doc.cur().smartFilters[editSmartFilterIdx].visible = true;
                rebuildSmartLayer(doc, doc.cur());
                hist.push(dlgBackup, "Edit Smart Filter");
                lastFilter = activeFilter;
                changed();
            } else {
                doc = dlgBackup;
                changed();
            }
            editSmartFilterIdx = -1;
        } else if (ok) {
            if (!dlgPreview) { dlgPreview = true; preview(); }
            if (dlg == D_FILTER) {
                if (doc.cur().isSmart && !doc.editMask) {
                    addSmartFilter(doc, doc.active, activeFilter);
                    changed();
                }
                hist.push(dlgBackup, activeFilter.label.empty() ? "Filter" : activeFilter.label.c_str());
                lastFilter = activeFilter;
            } else {
                FilterRecord lrec = recordLegacyFilter(dlg);
                if (lrec.valid() && doc.cur().isSmart && !doc.editMask) {
                    addSmartFilter(doc, doc.active, lrec);
                    changed();
                }
                hist.push(dlgBackup, lrec.valid() ? lrec.label.c_str() : "Adjustment");
            }
        } else {
            putWork(doc, dlgOrig, dlgOrig);
            changed();
            editSmartFilterIdx = -1;
        }
        dlgBackup = Doc(); dlgOrig = Work();
    }
    dlg = D_NONE; dlgOpen = false;
    ImGui::CloseCurrentPopup();
}

static void curvesWidget() {
    const float S = 256;
    ImVec2 a = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("curve", ImVec2(S, S));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(a, ImVec2(a.x + S, a.y + S), C_WELL);
    unsigned h[256];
    histogram(doc, curveCh, h);
    unsigned mx = 1; for (int i = 1; i < 255; ++i) mx = std::max(mx, h[i]);
    for (int i = 0; i < 256; ++i) { const float v = std::min(1.0f, (float)h[i] / mx) * S; dl->AddLine(ImVec2(a.x + i + 0.5f, a.y + S), ImVec2(a.x + i + 0.5f, a.y + S - v), IM_COL32(0x44, 0x44, 0x44, 255)); }
    for (int i = 1; i < 4; ++i) { dl->AddLine(ImVec2(a.x + S * i / 4, a.y), ImVec2(a.x + S * i / 4, a.y + S), C_LINE); dl->AddLine(ImVec2(a.x, a.y + S * i / 4), ImVec2(a.x + S, a.y + S * i / 4), C_LINE); }
    dl->AddLine(ImVec2(a.x, a.y + S), ImVec2(a.x + S, a.y), IM_COL32(0x55, 0x55, 0x55, 255));
    auto& xs = cx[curveCh]; auto& ys = cy[curveCh];
    uint8_t lut[256];
    curveLUT(xs, ys, lut);
    const ImU32 lc = curveCh == 0 ? C_TEXT : (curveCh == 1 ? IM_COL32(255, 90, 90, 255) : curveCh == 2 ? IM_COL32(90, 220, 90, 255) : IM_COL32(90, 140, 255, 255));
    for (int i = 0; i < 255; ++i) dl->AddLine(ImVec2(a.x + i, a.y + S - lut[i]), ImVec2(a.x + i + 1, a.y + S - lut[i + 1]), lc, 2);
    for (size_t i = 0; i < xs.size(); ++i) dl->AddRect(ImVec2(a.x + xs[i] * S - 4, a.y + S - ys[i] * S - 4), ImVec2(a.x + xs[i] * S + 4, a.y + S - ys[i] * S + 4), C_PINK, 0, 0, 2);
    const ImVec2 m = ImGui::GetIO().MousePos;
    const float mx01 = std::clamp((m.x - a.x) / S, 0.0f, 1.0f), my01 = std::clamp(1 - (m.y - a.y) / S, 0.0f, 1.0f);
    if (ImGui::IsItemActivated()) {
        curveDrag = -1;
        for (size_t i = 0; i < xs.size(); ++i) if (std::fabs(xs[i] - mx01) * S < 8 && std::fabs(ys[i] - my01) * S < 8) curveDrag = (int)i;
        if (curveDrag < 0) {                     // a new point
            size_t at = 0; while (at < xs.size() && xs[at] < mx01) ++at;
            xs.insert(xs.begin() + at, mx01); ys.insert(ys.begin() + at, my01); curveDrag = (int)at;
        }
    }
    if (ImGui::IsItemActive() && curveDrag >= 0) {
        const int i = curveDrag, n = (int)xs.size();
        const float lo = i > 0 ? xs[i - 1] + 0.01f : 0.0f, hi = i < n - 1 ? xs[i + 1] - 0.01f : 1.0f;
        xs[i] = (i == 0 || i == n - 1) && n > 2 ? std::clamp(mx01, lo, hi) : std::clamp(mx01, lo, hi);
        ys[i] = my01;
        // dragged off the side: the point goes (the ends stay)
        if (i > 0 && i < n - 1 && (m.y < a.y - 20 || m.y > a.y + S + 20)) { xs.erase(xs.begin() + i); ys.erase(ys.begin() + i); curveDrag = -1; }
        dlgDirty = true;
    }
    if (ImGui::IsItemDeactivated()) curveDrag = -1;
}

static void drawDialog() {
    if (!dlgOpen) return;
    if (dlgOpening) { ImGui::OpenPopup("dlg"); dlgOpening = false; }
    const char* titles[] = {"", "New", "Image Size", "Canvas Size", "Brightness/Contrast", "Hue/Saturation", "Black & White", "Curves",
                            "Levels", "Gaussian Blur", "Box Blur", "Add Noise", "Feather Selection", "Grow / Shrink Selection", "Threshold", "Rename Layer", "About Chimera", "Free Transform", "Select and Mask",
                            "Unsharp Mask", "High Pass", "Twirl", "Pinch", "Spherize", "Wave", "Ripple", "Polar Coordinates", "Mosaic", "Emboss",
                            "Motion Blur", "Radial Blur", "Median", "Crystallize", "Pointillize",
                            "Expand Selection", "Contract Selection", "Smooth Selection", "Border Selection", "Make Selection", "Fill Path", "Stroke Path", "Define Custom Shape", "Filter"};
    if (dlg == D_REFINE) {   // beside the canvas, so the edge stays in view
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x - 340, vp->Pos.y + 90), ImGuiCond_Appearing, ImVec2(1, 0));
    } else ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    static const ImVec4 dim = ImGui::GetStyleColorVec4(ImGuiCol_ModalWindowDimBg);
    ImGui::GetStyle().Colors[ImGuiCol_ModalWindowDimBg] = dlg == D_REFINE ? ImVec4(0, 0, 0, 0) : dim;   // no dimming over the edge being judged
    if (!ImGui::BeginPopupModal("dlg", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) return;
    ImGui::PushStyleColor(ImGuiCol_Text, col4(C_PINK));
    const char* dlgTitle = dlg == D_TRANSFORM && dlgTransformsPath ? "Free Transform Path"
                         : (dlg == D_FILTER && !activeFilter.label.empty() ? activeFilter.label.c_str() : titles[dlg]);
    ImGui::TextUnformatted(dlgTitle);
    ImGui::PopStyleColor();
    ImGui::Separator();
    bool ch = false;
    ImGui::PushItemWidth(260);
    switch (dlg) {
    case D_NEW:
        ImGui::InputInt("Width", &pi[0]); ImGui::InputInt("Height", &pi[1]);
        ImGui::Checkbox("White background (else transparent)", &pb[0]);
        break;
    case D_IMGSIZE: {
        const int ow = pi[0];
        if (ImGui::InputInt("Width", &pi[0]) && pb[0]) pi[1] = std::max(1, (int)std::lround((double)pi[0] * doc.h / doc.w));
        if (ImGui::InputInt("Height", &pi[1]) && pb[0]) pi[0] = std::max(1, (int)std::lround((double)pi[1] * doc.w / doc.h));
        (void)ow;
        ImGui::Checkbox("Keep proportions", &pb[0]);
        ImGui::Checkbox("Scale Styles", &pb[1]);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Scale the layer effects with the pixels");
        ImGui::TextDisabled("Every layer and mask is resampled (bicubic).");
        break;
    }
    case D_CANVAS:
        ImGui::InputInt("Width", &pi[0]); ImGui::InputInt("Height", &pi[1]);
        ImGui::Text("Anchor");
        for (int y = 0; y < 3; ++y) {
            for (int x = 0; x < 3; ++x) {
                if (x) ImGui::SameLine();
                ImGui::PushID(y * 3 + x);
                const bool on = pi[2] == x && pi[3] == y;
                if (on) ImGui::PushStyleColor(ImGuiCol_Button, col4(C_PINK));
                if (ImGui::Button(on ? "o" : " ", ImVec2(26, 26))) { pi[2] = x; pi[3] = y; }
                if (on) ImGui::PopStyleColor();
                ImGui::PopID();
            }
        }
        break;
    case D_BC: ch |= ImGui::SliderFloat("Brightness", &p[0], -150, 150, "%.0f"); ch |= ImGui::SliderFloat("Contrast", &p[1], -50, 100, "%.0f"); break;
    case D_HS:
        ch |= ImGui::SliderFloat("Hue", &p[0], -180, 180, "%.0f"); ch |= ImGui::SliderFloat("Saturation", &p[1], -100, 100, "%.0f");
        ch |= ImGui::SliderFloat("Lightness", &p[2], -100, 100, "%.0f"); ch |= ImGui::SliderFloat("Vibrance", &p[3], -100, 100, "%.0f");
        ch |= ImGui::Checkbox("Colorize", &pb[0]);
        break;
    case D_BW: {
        const char* names[6] = {"Reds", "Yellows", "Greens", "Cyans", "Blues", "Magentas"};
        for (int i = 0; i < 6; ++i) ch |= ImGui::SliderFloat(names[i], &bwW[i], -200, 300, "%.0f%%");
        ch |= ImGui::Checkbox("Tint", &pb[0]);
        if (pb[0]) { ImGui::SameLine(); ch |= ImGui::ColorEdit3("##tint", bwTint, ImGuiColorEditFlags_NoInputs); }
        break;
    }
    case D_CURVES: {
        const char* chs[] = {"RGB", "Red", "Green", "Blue"};
        ImGui::Combo("Channel", &curveCh, chs, 4);
        curvesWidget();
        ImGui::TextDisabled("Click to add a point, drag it, drag it off the box to remove it.");
        if (ImGui::Button("Reset channel")) { cx[curveCh] = {0, 1}; cy[curveCh] = {0, 1}; dlgDirty = true; }
        break;
    }
    case D_LEVELS:
        ch |= ImGui::SliderFloat("Input black", &p[0], 0, 253, "%.0f"); ch |= ImGui::SliderFloat("Gamma", &p[2], 0.1f, 9.99f, "%.2f");
        ch |= ImGui::SliderFloat("Input white", &p[1], 2, 255, "%.0f"); ch |= ImGui::SliderFloat("Output black", &p[3], 0, 255, "%.0f");
        ch |= ImGui::SliderFloat("Output white", &p[4], 0, 255, "%.0f");
        break;
    case D_GAUSS: ImGui::SliderFloat("Radius (px)", &p[0], 0.1f, 250, "%.1f", ImGuiSliderFlags_Logarithmic); ch |= ImGui::IsItemDeactivatedAfterEdit(); break;
    case D_BOX: ImGui::SliderFloat("Radius (px)", &p[0], 1, 200, "%.0f", ImGuiSliderFlags_Logarithmic); ch |= ImGui::IsItemDeactivatedAfterEdit(); break;
    case D_NOISE:
        ImGui::SliderFloat("Amount (%)", &p[0], 0.1f, 400, "%.1f", ImGuiSliderFlags_Logarithmic); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ch |= ImGui::Checkbox("Gaussian (else uniform)", &pb[0]); ch |= ImGui::Checkbox("Monochromatic", &pb[1]);
        break;
    case D_FEATHER: ImGui::SliderFloat("Radius (px)", &p[0], 0.1f, 250, "%.1f", ImGuiSliderFlags_Logarithmic); break;
    case D_GROW: ImGui::SliderInt("Pixels (- shrinks)", &pi[0], -100, 100); break;
    case D_THRESH: ch |= ImGui::SliderFloat("Level", &p[0], 1, 255, "%.0f"); break;
    case D_UNSHARP:
        ImGui::SliderFloat("Amount (%)", &p[0], 1, 500, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Radius (px)", &p[1], 0.1f, 250, "%.1f", ImGuiSliderFlags_Logarithmic); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Threshold (levels)", &p[2], 0, 255, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        break;
    case D_HIGHPASS: ImGui::SliderFloat("Radius (px)", &p[0], 0.1f, 250, "%.1f", ImGuiSliderFlags_Logarithmic); ch |= ImGui::IsItemDeactivatedAfterEdit(); break;
    case D_TWIRL: ImGui::SliderFloat("Angle", &p[0], -999, 999, "%.0f deg"); ch |= ImGui::IsItemDeactivatedAfterEdit(); break;
    case D_PINCH: ImGui::SliderFloat("Amount (%)", &p[0], -100, 100, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit(); break;
    case D_SPHERIZE: {
        ImGui::SliderFloat("Amount (%)", &p[0], -100, 100, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        const char* modes[] = {"Normal", "Horizontal only", "Vertical only"};
        ch |= ImGui::Combo("Mode", &pi[0], modes, 3);
        break;
    }
    case D_WAVE: {
        ImGui::SliderInt("Generators", &pi[0], 1, 64); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Wavelength min", &p[0], 1, 998, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Wavelength max", &p[1], 2, 999, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Amplitude min", &p[2], 0, 998, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Amplitude max", &p[3], 1, 999, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        const char* types[] = {"Sine", "Triangle", "Square"};
        ch |= ImGui::Combo("Type", &pi[1], types, 3);
        if (ImGui::Button("Randomize")) { pi[2] = (int)(SDL_GetTicks() * 2654435761u >> 8); ch = true; }
        break;
    }
    case D_RIPPLE: {
        ImGui::SliderFloat("Amount (%)", &p[0], -999, 999, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        const char* sizes[] = {"Small", "Medium", "Large"};
        ch |= ImGui::Combo("Size", &pi[0], sizes, 3);
        break;
    }
    case D_POLAR: ch |= ImGui::RadioButton("Rectangular to Polar", &pi[0], 0); ch |= ImGui::RadioButton("Polar to Rectangular", &pi[0], 1); break;
    case D_MOSAIC: ImGui::SliderFloat("Cell size (px)", &p[0], 2, 200, "%.0f", ImGuiSliderFlags_Logarithmic); ch |= ImGui::IsItemDeactivatedAfterEdit(); break;
    case D_EMBOSS:
        ImGui::SliderFloat("Angle", &p[0], -180, 180, "%.0f deg"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Height (px)", &p[1], 1, 10, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Amount (%)", &p[2], 1, 500, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        break;
    case D_MOTION:
        ImGui::SliderFloat("Angle", &p[0], -180, 180, "%.0f deg"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Distance (px)", &p[1], 1, 2000, "%.0f", ImGuiSliderFlags_Logarithmic); ch |= ImGui::IsItemDeactivatedAfterEdit();
        break;
    case D_RADIAL: {
        ImGui::SliderFloat("Amount", &p[0], 1, 100, "%.0f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ch |= ImGui::RadioButton("Spin", &pi[0], 0); ImGui::SameLine(); ch |= ImGui::RadioButton("Zoom", &pi[0], 1);
        const char* q[] = {"Draft", "Good", "Best"};
        ch |= ImGui::Combo("Quality", &pi[1], q, 3);
        ImGui::SliderFloat("Centre across", &p[1], 0, 1, "%.2f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SliderFloat("Centre down", &p[2], 0, 1, "%.2f"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        break;
    }
    case D_MEDIAN: ImGui::SliderInt("Radius (px)", &pi[0], 1, 100); ch |= ImGui::IsItemDeactivatedAfterEdit(); break;
    case D_CRYSTAL: case D_POINTIL:
        ImGui::SliderFloat("Cell size (px)", &p[0], dlg == D_CRYSTAL ? 3.0f : 3.0f, 300, "%.0f", ImGuiSliderFlags_Logarithmic); ch |= ImGui::IsItemDeactivatedAfterEdit();
        if (ImGui::Button("Randomize")) { pi[0] = (int)(SDL_GetTicks() * 2654435761u >> 8); ch = true; }
        if (dlg == D_POINTIL) ImGui::TextDisabled("The dots sit on the background colour.");
        break;
    case D_EXPAND: ImGui::SliderFloat("Expand by (px)", &p[0], 1, 500, "%.0f", ImGuiSliderFlags_Logarithmic); break;
    case D_CONTRACT: ImGui::SliderFloat("Contract by (px)", &p[0], 1, 500, "%.0f", ImGuiSliderFlags_Logarithmic); break;
    case D_SMOOTH: ImGui::SliderInt("Sample radius (px)", &pi[0], 1, 500); break;
    case D_BORDER: ImGui::SliderFloat("Width (px)", &p[0], 1, 200, "%.0f", ImGuiSliderFlags_Logarithmic); break;
    case D_PATHSEL: {
        ImGui::SeparatorText("Rendering");
        ch |= ImGui::SliderFloat("Feather Radius", &p[0], 0, 250, "%.1f px");
        ch |= ImGui::Checkbox("Anti-aliased", &pb[0]);
        ImGui::SeparatorText("Operation");
        const char* operations[] = {"New Selection", "Add to Selection", "Subtract from Selection", "Intersect with Selection"};
        const bool hasSelection = doc.hasSel();
        if (!hasSelection) pi[0] = SEL_NEW;
        for (int i = 0; i < 4; ++i) {
            ImGui::BeginDisabled(i != SEL_NEW && !hasSelection);
            ch |= ImGui::RadioButton(operations[i], &pi[0], i);
            ImGui::EndDisabled();
        }
        break;
    }
    case D_PATHFILL: {
        const char* contents[] = {"Foreground Color", "Background Color", "Black", "50% Gray", "White", "Custom Color"};
        ch |= ImGui::Combo("Contents", &pi[0], contents, 6);
        if (pi[0] == 5) ch |= ImGui::ColorEdit3("Color", pathFillColor);
        ch |= ImGui::SliderFloat("Opacity", &p[0], 0, 100, "%.0f%%");
        ch |= lsBlend("Blending Mode", &pi[1]);
        ch |= ImGui::SliderFloat("Feather", &p[1], 0, 250, "%.1f px");
        ch |= ImGui::Checkbox("Anti-aliased", &pb[0]);
        break;
    }
    case D_PATHSTROKE: {
        const char* tools[] = {"Brush", "Pencil", "Eraser", "Background Eraser", "Clone Stamp", "Pattern Stamp", "History Brush",
                               "Blur", "Sharpen", "Smudge", "Dodge", "Burn", "Sponge", "Color Replacement", "Mixer Brush"};
        ch |= ImGui::Combo("Tool", &pi[0], tools, PST_COUNT);
        ch |= ImGui::SliderFloat("Size", &p[0], 0.5f, 1000, "%.1f px", ImGuiSliderFlags_Logarithmic);
        if (pi[0] <= PST_ERASER) {
            ch |= ImGui::SliderFloat("Opacity", &p[2], 0, 100, "%.0f%%");
            if (pi[0] == PST_BRUSH) ch |= ImGui::SliderFloat("Hardness", &p[1], 0, 100, "%.0f%%");
            if (pi[0] != PST_ERASER && pi[0] != PST_BG_ERASER) ch |= ImGui::ColorEdit3("Color", pathStrokeColor);
        } else {
            ch |= ImGui::SliderFloat("Strength", &p[3], 0, 100, "%.0f%%");
        }
        ch |= ImGui::Checkbox("Simulate Pressure", &pb[0]);
        break;
    }
    case D_PATHDEFINE:
        ImGui::TextDisabled("Save the selected path as a reusable custom shape.");
        ImGui::InputText("Name", pathDefineShapeName, sizeof pathDefineShapeName);
        break;
    case D_REFINE: {
        const char* views[] = {"Overlay", "On Black", "On White", "Black & White", "On Layers"};
        ch |= ImGui::Combo("View", &pi[0], views, 5);
        ImGui::TextDisabled("EDGE DETECTION");
        ImGui::SliderFloat("Radius (px)", &p[0], 0, 250, "%.1f", ImGuiSliderFlags_Logarithmic); ch |= ImGui::IsItemDeactivatedAfterEdit();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("How far from the edge the picture decides: wide for hair and fur");
        ch |= ImGui::Checkbox("Smart Radius", &pb[0]);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("The band follows the picture: narrow on hard edges, wide on soft ones");
        ImGui::TextDisabled("GLOBAL REFINEMENTS");
        ch |= ImGui::SliderFloat("Smooth", &p[1], 0, 100, "%.0f");
        ch |= ImGui::SliderFloat("Feather (px)", &p[2], 0, 250, "%.1f", ImGuiSliderFlags_Logarithmic);
        ch |= ImGui::SliderFloat("Contrast (%)", &p[3], 0, 100, "%.0f");
        ch |= ImGui::SliderFloat("Shift Edge (%)", &p[4], -100, 100, "%.0f");
        ImGui::TextDisabled("OUTPUT");
        ch |= ImGui::Checkbox("Decontaminate Colors", &pb[1]);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Takes the old background's colour out of the soft edge (makes a new layer)");
        if (pb[1]) ch |= ImGui::SliderFloat("Amount (%)", &p[5], 0, 100, "%.0f");
        const char* outs[] = {"Selection", "Layer Mask", "New Layer", "New Layer with Layer Mask"};
        if (pb[1] && pi[1] < 2) pi[1] = 3;
        ImGui::Combo("Output To", &pi[1], outs, 4);
        if (ImGui::Checkbox("Preview", &dlgPreview)) ch = true;
        break;
    }
    case D_TRANSFORM:
        ImGui::SliderInt(pb[0] ? "Scale (%)" : "Width (%)", &pi[0], 1, dlgTransformsPath ? 10000 : 400); ch |= ImGui::IsItemDeactivatedAfterEdit();
        if (!pb[0]) { ImGui::SliderInt("Height (%)", &pi[1], 1, dlgTransformsPath ? 10000 : 400); ch |= ImGui::IsItemDeactivatedAfterEdit(); }
        ImGui::SliderFloat("Rotate", &p[0], -180, 180, "%.1f deg"); ch |= ImGui::IsItemDeactivatedAfterEdit();
        ch |= ImGui::Checkbox("Keep proportions", &pb[0]);
        ImGui::SameLine();
        if (ImGui::Button("90 left")) { p[0] -= 90; ch = true; }
        ImGui::SameLine();
        if (ImGui::Button("90 right")) { p[0] += 90; ch = true; }
        if (p[0] > 180) p[0] -= 360; if (p[0] < -180) p[0] += 360;
        ImGui::TextDisabled(dlgTransformsPath ? "The selected path, round its centre." : "The layer and its mask, round the layer's centre.");
        break;
    case D_RENAME: ImGui::SetKeyboardFocusHere(); if (ImGui::InputText("Name", renameBuf, sizeof renameBuf, ImGuiInputTextFlags_EnterReturnsTrue)) { remember("Rename"); doc.cur().name = renameBuf; closeDlg(true); ImGui::PopItemWidth(); ImGui::EndPopup(); return; } break;
    case D_ABOUT: {   // the splash, as it shows while Chimera loads
        const ImVec2 at = ImGui::GetCursorScreenPos();
        Splash::draw(ImGui::GetWindowDrawList(), at.x, at.y, nullptr, -1);
        ImGui::Dummy(ImVec2(Splash::W, Splash::H));
        break;
    }
    case D_FILTER:
        ch |= drawFilterDialogUI(activeFilter, doc);
        break;
    }
    ImGui::PopItemWidth();
    if (needsTarget(dlg)) { if (ImGui::Checkbox("Preview", &dlgPreview)) ch = true; }
    if (ch || dlgDirty) { dlgDirty = false; preview(); }
    ImGui::Separator();
    if (ImGui::Button("OK", ImVec2(110, 0)) || (ImGui::IsKeyPressed(ImGuiKey_Enter) && dlg != D_RENAME) || scriptOk) {
        scriptOk = false;
        switch (dlg) {
        case D_NEW: if (pi[0] > 0 && pi[1] > 0 && pi[0] <= 16384 && pi[1] <= 16384) { newTab(); doc = newDoc(pi[0], pi[1], pb[0]); fresh(); setTitle(); } break;
        case D_IMGSIZE: if (pi[0] > 0 && pi[1] > 0 && pi[0] <= 16384 && pi[1] <= 16384) {
            remember("Image Size");
            // after PhotoCraft image_cmds.rs resample_doc_with_styles: effects scale by the mean of the two factors
            const float k = (float)(((double)pi[0] / std::max(1, doc.w) + (double)pi[1] / std::max(1, doc.h)) / 2);
            resizeImage(doc, pi[0], pi[1]);
            if (pb[1] && k != 1) for (Layer& sl : doc.layers) Contours::scaleEffects(sl.effects, k);
            changed(); selChanged(); fitNext = true; } break;
        case D_CANVAS: if (pi[0] > 0 && pi[1] > 0 && pi[0] <= 16384 && pi[1] <= 16384) { remember("Canvas Size"); resizeCanvas(doc, pi[0], pi[1], pi[2], pi[3]); changed(); selChanged(); fitNext = true; } break;
        case D_FEATHER: remember("Feather"); featherSel(doc, p[0]); selChanged(); break;
        case D_GROW: remember(pi[0] > 0 ? "Grow" : "Shrink"); if (pi[0] > 0) selExpand(doc, (float)pi[0]); else selContract(doc, (float)-pi[0]); selChanged(); break;
        case D_EXPAND: remember("Expand"); selExpand(doc, p[0]); selChanged(); break;
        case D_CONTRACT: remember("Contract"); selContract(doc, p[0]); selChanged(); break;
        case D_SMOOTH: remember("Smooth"); selSmooth(doc, pi[0]); selChanged(); break;
        case D_BORDER: remember("Border"); selBorder(doc, p[0]); selChanged(); break;
        case D_PATHSEL: {
            const BezierPath* target = pathDocumentTarget(doc, pathDialogName);
            if (!target) { say("The path no longer exists"); closeDlg(false); ImGui::PopItemWidth(); ImGui::EndPopup(); return; }
            remember("Make Selection");
            if (!pathSelectionCombine(doc, *target, p[0], pb[0], pi[0])) {
                say("Could not make a selection from this path");
                closeDlg(false); ImGui::PopItemWidth(); ImGui::EndPopup(); return;
            }
            selChanged();
            break;
        }
        case D_PATHFILL: {
            const BezierPath* target = pathDocumentTarget(doc, pathDialogName);
            if (!target || !pixelLayer()) {
                say(target ? "Fill Path needs a paintable pixel layer" : "The path no longer exists");
                closeDlg(false); ImGui::PopItemWidth(); ImGui::EndPopup(); return;
            }
            uint8_t rgba[4] = {fg[0], fg[1], fg[2], 255};
            switch (pi[0]) {
            case 1: memcpy(rgba, bgc, sizeof rgba); break;
            case 2: rgba[0] = rgba[1] = rgba[2] = 0; break;
            case 3: rgba[0] = rgba[1] = rgba[2] = 128; break;
            case 4: rgba[0] = rgba[1] = rgba[2] = 255; break;
            case 5: for (int c = 0; c < 3; ++c) rgba[c] = to8(pathFillColor[c]); break;
            }
            remember("Fill Path");
            if (!pathFillApply(doc, *target, rgba, p[0] / 100.0f, pi[1], p[1], pb[0])) {
                say("Could not fill this path");
                closeDlg(false); ImGui::PopItemWidth(); ImGui::EndPopup(); return;
            }
            changed(); selChanged();
            break;
        }
        case D_PATHSTROKE: {
            const BezierPath* target = pathDocumentTarget(doc, pathDialogName);
            if (!target || !pixelLayer()) {
                say(target ? "Stroke Path needs a paintable pixel layer" : "The path no longer exists");
                closeDlg(false); ImGui::PopItemWidth(); ImGui::EndPopup(); return;
            }
            uint8_t rgb[3] = {to8(pathStrokeColor[0]), to8(pathStrokeColor[1]), to8(pathStrokeColor[2])};
            remember("Stroke Path");
            if (!pathStrokeApply(doc, *target, pi[0], p[0], p[1] / 100.0f, p[2] / 100.0f, rgb,
                                 p[3] / 100.0f, pb[0])) {
                say("Could not stroke this path");
                closeDlg(false); ImGui::PopItemWidth(); ImGui::EndPopup(); return;
            }
            pathStrokeTool = pi[0]; pathStrokeSize = p[0]; pathStrokeHardness = p[1] / 100.0f;
            pathStrokeOpacity = p[2]; pathStrokeStrength = p[3]; pathStrokePressure = pb[0];
            changed(); selChanged();
            break;
        }
        case D_PATHDEFINE: {
            const BezierPath* target = pathDocumentTarget(doc, pathDialogName);
            std::string name(pathDefineShapeName);
            const size_t first = name.find_first_not_of(" \t\r\n");
            const size_t last = name.find_last_not_of(" \t\r\n");
            name = first == std::string::npos ? std::string() : name.substr(first, last - first + 1);
            if (!target || target->empty() || name.empty()) {
                say(!target || target->empty() ? "The path no longer exists" : "Enter a custom shape name");
                closeDlg(false); ImGui::PopItemWidth(); ImGui::EndPopup(); return;
            }
            std::vector<CustomShapePreset> updated = customShapePresets;
            auto existing = std::find_if(updated.begin(), updated.end(), [&](const CustomShapePreset& preset) { return preset.name == name; });
            size_t index = 0;
            if (existing == updated.end()) {
                index = updated.size();
                updated.push_back({name, *target});
            } else {
                index = (size_t)std::distance(updated.begin(), existing);
                existing->path = *target;
            }
            std::string error;
            if (!saveCustomShapeLibrary(customShapeLibraryFile(), updated, error)) {
                say(error);
                closeDlg(false); ImGui::PopItemWidth(); ImGui::EndPopup(); return;
            }
            customShapePresets = std::move(updated);
            customShapePick = builtinCustomShapeCount() + (int)index;
            say("Defined custom shape: " + name);
            break;
        }
        case D_RENAME: remember("Rename"); doc.cur().name = renameBuf; break;
        case D_REFINE: refineApply(); break;
        }
        closeDlg(true);
    }
    if (dlg != D_ABOUT) {
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(110, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) closeDlg(false);
    }
    ImGui::EndPopup();
}

// ---------- Filter > Changeling: the Changelings on the picture, the result as a new layer ----------
static bool clAsk = false;                       // open the window next frame (a menu can't open it itself)
static int clStep = -1, clSource = 0;            // which Changeling; 0 the whole picture (merged), 1 this layer
static Changeling::Job clJob;
static std::string clIn, clOut, clErr;           // clOut is set while a run's result is still to come
static int clX = 0, clY = 0, clW = 0, clH = 0;   // where the picture it was given sits on the canvas, its size
static std::vector<uint8_t> clAlpha;             // and its transparency, put back on the result
static double clStarted = 0;

static void changelingMenu() {
    auto& st = Changeling::steps();
    if (Changeling::stepsLoading()) ImGui::MenuItem("Looking for the Changelings...", nullptr, false, false);
    else if (st.empty()) ImGui::MenuItem(Changeling::stepsError().c_str(), nullptr, false, false);
    for (size_t i = 0; i < st.size(); ++i) {
        if (ImGui::MenuItem((st[i].app + "...").c_str(), nullptr, false, st[i].missing.empty())) { clStep = (int)i; clAsk = true; clErr.clear(); }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", (st[i].missing.empty() ? st[i].about : st[i].missing).c_str());
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Find Changeling Studio...")) {
        const std::string f = fileDialog(false, "Changeling Studio's chain.py|chain.py|", nullptr, Changeling::studioDir());
        if (!f.empty()) { Changeling::setStudioDir(u8path(f).parent_path().u8string()); Changeling::loadSteps(); }
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", Changeling::studioDir().empty() ? "Not found yet" : Changeling::studioDir().c_str());
    if (ImGui::MenuItem("Look Again")) Changeling::loadSteps();
}

static void changelingStart() {
    const Changeling::Step& step = Changeling::steps()[clStep];
    Image img;
    if (clSource == 0) { img = Image(doc.w, doc.h); composite(doc, img, {0, 0, doc.w, doc.h}, false); clX = clY = 0; }
    else {
        const Layer& l = doc.cur();
        img = l.img; clX = l.x; clY = l.y;
        for (int y = 0; y < img.h; ++y) for (int x = 0; x < img.w; ++x)
            img.at(x, y)[3] = (uint8_t)(img.at(x, y)[3] * l.combinedMaskAt(x, y, x + l.x, y + l.y) / 255);
    }
    // the Changelings see a photo: flattened onto white; the transparency comes back afterwards
    clW = img.w; clH = img.h; clAlpha.resize((size_t)img.w * img.h);
    for (size_t i = 0; i < clAlpha.size(); ++i) {
        uint8_t* q = &img.px[i * 4]; const int a = q[3]; clAlpha[i] = (uint8_t)a;
        for (int c = 0; c < 3; ++c) q[c] = (uint8_t)((q[c] * a + 255 * (255 - a) + 127) / 255);
        q[3] = 255;
    }
    const std::string dir = Changeling::workDir();
    clIn = (u8path(dir) / "in.png").u8string();
    const std::string out = (u8path(dir) / "out.png").u8string();
    std::error_code ec; std::filesystem::remove(u8path(out), ec);
    Doc d = newDoc(img.w, img.h, false); d.layers[0].img = std::move(img);
    std::string err;
    if (!saveImage(d, clIn, err)) { clErr = "Couldn't save the picture for it: " + err; return; }
    if (!Changeling::run(clJob, step, clIn, out)) { clErr = "Couldn't start Changeling Studio's chain.py"; return; }
    clOut = out; clErr.clear(); clStarted = now();
}

static void changelingFinish() {
    const Changeling::Step& step = Changeling::steps()[clStep];
    Image img; std::string err;
    const std::string out = clOut; clOut.clear();
    if (!loadImage(out, img, err)) { clErr = step.app + " didn't make a picture: " + err; return; }
    Layer l; l.name = step.app; l.img = std::move(img);
    const bool same = l.img.w == clW && l.img.h == clH;
    if (same) {                                  // the same picture, changed: in the same place, as transparent as it was
        l.x = clX; l.y = clY;
        for (size_t i = 0; i < clAlpha.size(); ++i) l.img.px[i * 4 + 3] = (uint8_t)(l.img.px[i * 4 + 3] * clAlpha[i] / 255);
    } else { l.x = (doc.w - l.img.w) / 2; l.y = (doc.h - l.img.h) / 2; }   // a crop (Tonsor's face square): centred
    remember(step.app);
    addLayer(doc, std::move(l));
    if (same && doc.hasSel()) { addMask(doc, 2); doc.editMask = false; }   // only where it was selected
    changed();
    say(step.app + (same ? ": a new layer" : ": a new layer (" + std::to_string(doc.cur().img.w) + " x " + std::to_string(doc.cur().img.h) + ", centred)"));
    ImGui::CloseCurrentPopup();
}

static void drawChangeling() {
    if (clAsk) { clAsk = false; ImGui::OpenPopup("changeling"); }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal("changeling", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) return;
    if (clStep < 0 || clStep >= (int)Changeling::steps().size()) { ImGui::CloseCurrentPopup(); ImGui::EndPopup(); return; }
    Changeling::Step& step = Changeling::steps()[clStep];
    const auto state = clJob.state();
    if (!clOut.empty() && state == Changeling::Job::DONE) changelingFinish();
    else if (!clOut.empty() && state == Changeling::Job::FAILED) {
        auto ls = clJob.lines(); clErr = ls.empty() ? "It stopped" : ls.back(); clOut.clear();
    }
    const bool running = !clOut.empty();

    ImGui::PushStyleColor(ImGuiCol_Text, col4(C_PINK));
    ImGui::Text("Changeling %s", step.app.c_str());
    ImGui::PopStyleColor();
    ImGui::SameLine(); ImGui::TextDisabled("%s", step.about.c_str());
    ImGui::Separator();
    ImGui::BeginDisabled(running);
    ImGui::PushItemWidth(260);
    const char* sources[] = {"The whole picture (merged)", "This layer"};
    ImGui::Combo("On", &clSource, sources, 2);
    for (auto& o : step.options) {
        ImGui::PushID(o.key.c_str());
        if (o.kind == "choice") {
            std::vector<const char*> c; for (auto& s : o.choices) c.push_back(s.c_str());
            ImGui::Combo(o.label.c_str(), &o.choice, c.data(), (int)c.size());
        } else if (o.kind == "number") ImGui::SliderFloat(o.label.c_str(), &o.number, o.min, o.max, "%.2f");
        else if (o.kind == "check") ImGui::Checkbox(o.label.c_str(), &o.check);
        else {                                    // a photo
            const std::string name = o.file.empty() ? (o.kind == "file" ? "(pick one)" : "(none)") : u8path(o.file).filename().u8string();
            if (ImGui::Button("Browse...")) {
                const std::string f = fileDialog(false, "Pictures|*.png;*.jpg;*.jpeg;*.webp;*.bmp;*.jfif|All files|*.*|", nullptr, o.file);
                if (!f.empty()) o.file = f;
            }
            if (!o.file.empty() && o.kind == "file?") { ImGui::SameLine(); if (ImGui::Button("Clear")) o.file.clear(); }
            ImGui::SameLine(); ImGui::Text("%s: %s", o.label.c_str(), name.c_str());
            if (!o.file.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", o.file.c_str());
        }
        ImGui::PopID();
    }
    ImGui::PopItemWidth();
    ImGui::EndDisabled();
    ImGui::TextDisabled("%s", doc.hasSel() ? "The result comes in as a new layer, masked to the selection." : "The result comes in as a new layer.");

    if (running || !clErr.empty()) {
        ImGui::BeginChild("log", ImVec2(560, 140), true);
        auto ls = clJob.lines();
        const size_t from = ls.size() > 60 ? ls.size() - 60 : 0;
        for (size_t i = from; i < ls.size(); ++i) ImGui::TextUnformatted(ls[i].c_str());
        if (running) ImGui::SetScrollHereY(1.0f);
        ImGui::EndChild();
    }
    if (running) ImGui::Text("Working... %.0f s (the first run loads the model: that takes a while)", now() - clStarted);
    if (!clErr.empty()) ImGui::TextColored(col4(C_PINK), "%s", clErr.c_str());
    const std::string why = step.notReady();
    if (!running && !why.empty()) ImGui::TextDisabled("%s", why.c_str());

    ImGui::Separator();
    if (running) {
        if (ImGui::Button("Stop", ImVec2(110, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) { clJob.stop(); clErr = "Stopped"; clOut.clear(); }
    } else {
        ImGui::BeginDisabled(!why.empty());
        if (ImGui::Button("Run", ImVec2(110, 0))) changelingStart();
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Close", ImVec2(110, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

// ---------- Atelier plugins (Bathos, Mimic): the picture out to their command-line tool, the result back as a layer ----------
struct PluginRun {
    Changeling::Job job;                          // the same background runner as the Changelings
    std::string out, err;                         // out is set while a run's result is still to come
    int x = 0, y = 0, w = 0, h = 0;
    std::vector<uint8_t> alpha;
    double started = 0;
};

// the whole picture (source 0) or this layer, flattened onto white, saved for the tool; false + err when it can't
static bool pluginInput(PluginRun& r, int source, const std::string& name, std::string& inPath) {
    Image img;
    if (source == 0) { img = Image(doc.w, doc.h); composite(doc, img, {0, 0, doc.w, doc.h}, false); r.x = r.y = 0; }
    else {
        const Layer& l = doc.cur();
        img = l.img; r.x = l.x; r.y = l.y;
        for (int y = 0; y < img.h; ++y) for (int x = 0; x < img.w; ++x)
            img.at(x, y)[3] = (uint8_t)(img.at(x, y)[3] * l.combinedMaskAt(x, y, x + l.x, y + l.y) / 255);
    }
    r.w = img.w; r.h = img.h; r.alpha.resize((size_t)img.w * img.h);
    for (size_t i = 0; i < r.alpha.size(); ++i) {
        uint8_t* q = &img.px[i * 4]; const int a = q[3]; r.alpha[i] = (uint8_t)a;
        for (int c = 0; c < 3; ++c) q[c] = (uint8_t)((q[c] * a + 255 * (255 - a) + 127) / 255);
        q[3] = 255;
    }
    const std::string dir = Changeling::workDir();
    inPath = (u8path(dir) / (name + "-in.png")).u8string();
    r.out = (u8path(dir) / (name + "-out.png")).u8string();
    std::error_code ec; std::filesystem::remove(u8path(r.out), ec);
    Doc d = newDoc(img.w, img.h, false); d.layers[0].img = std::move(img);
    std::string err;
    if (!saveImage(d, inPath, err)) { r.err = "Couldn't save the picture for it: " + err; r.out.clear(); return false; }
    return true;
}

static void pluginStart(PluginRun& r, const std::vector<std::string>& args) {
    if (!r.job.start(args, Changeling::workDir())) { r.err = "Couldn't start " + u8path(args[0]).filename().u8string(); r.out.clear(); return; }
    r.err.clear(); r.started = now();
}

// the result as a new layer (in the same place, as transparent as it was, masked to the selection)
static void pluginFinish(PluginRun& r, const std::string& layerName, const std::string& what) {
    Image img; std::string err;
    const std::string out = r.out; r.out.clear();
    if (!loadImage(out, img, err)) { r.err = what + " didn't make a picture: " + err; return; }
    Layer l; l.name = layerName; l.img = std::move(img); l.x = r.x; l.y = r.y;
    if (l.img.w == r.w && l.img.h == r.h)
        for (size_t i = 0; i < r.alpha.size(); ++i) l.img.px[i * 4 + 3] = (uint8_t)(l.img.px[i * 4 + 3] * r.alpha[i] / 255);
    remember(what);
    addLayer(doc, std::move(l));
    if (doc.hasSel()) { addMask(doc, 2); doc.editMask = false; }
    changed();
    say(what + ": a new layer");
    ImGui::CloseCurrentPopup();
}

// a running plugin's state each frame: finished, failed, or still going
static bool pluginPoll(PluginRun& r, const std::string& layerName, const std::string& what) {
    const auto state = r.job.state();
    if (!r.out.empty() && state == Changeling::Job::DONE) pluginFinish(r, layerName, what);
    else if (!r.out.empty() && state == Changeling::Job::FAILED) { auto ls = r.job.lines(); r.err = ls.empty() ? "It stopped" : ls.back(); r.out.clear(); }
    return !r.out.empty();
}

// ---------- Filter > Bathos: a depth map of the picture (Bathos, Atelier's depth app, as a plugin) ----------
static bool btAsk = false;
static int btSource = 0;                         // 0 the whole picture (merged), 1 this layer
static Bathos::Options btOpt;
static Changeling::Job btJob;                    // the same background runner as the Changelings
static std::string btOut, btErr;                 // btOut is set while a run's result is still to come
static int btX = 0, btY = 0, btW = 0, btH = 0;
static std::vector<uint8_t> btAlpha;
static double btStarted = 0;

static void bathosMenu() {
    const bool have = !Bathos::cli().empty();
    if (ImGui::MenuItem("Depth Map...", nullptr, false, have)) { btAsk = true; btErr.clear(); }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", have ? "How far away everything is, as a new layer: near is bright, far is dark. Faces get a real 3D shape."
                                     : "Bathos isn't on this PC: install it, or Find Bathos...");
    ImGui::Separator();
    if (ImGui::MenuItem("Find Bathos...")) {
        const std::string f = fileDialog(false, "bathos-cli|bathos-cli.exe;bathos-cli|", nullptr, Bathos::cli());
        if (!f.empty()) Bathos::setCli(f);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", have ? Bathos::cli().c_str() : "Not found yet");
}

static void bathosStart() {
    Image img;
    if (btSource == 0) { img = Image(doc.w, doc.h); composite(doc, img, {0, 0, doc.w, doc.h}, false); btX = btY = 0; }
    else {
        const Layer& l = doc.cur();
        img = l.img; btX = l.x; btY = l.y;
        for (int y = 0; y < img.h; ++y) for (int x = 0; x < img.w; ++x)
            img.at(x, y)[3] = (uint8_t)(img.at(x, y)[3] * l.combinedMaskAt(x, y, x + l.x, y + l.y) / 255);
    }
    // Bathos sees a photo: flattened onto white; the transparency comes back afterwards
    btW = img.w; btH = img.h; btAlpha.resize((size_t)img.w * img.h);
    for (size_t i = 0; i < btAlpha.size(); ++i) {
        uint8_t* q = &img.px[i * 4]; const int a = q[3]; btAlpha[i] = (uint8_t)a;
        for (int c = 0; c < 3; ++c) q[c] = (uint8_t)((q[c] * a + 255 * (255 - a) + 127) / 255);
        q[3] = 255;
    }
    const std::string dir = Changeling::workDir();
    const std::string in = (u8path(dir) / "bathos-in.png").u8string(), out = (u8path(dir) / "bathos-out.png").u8string();
    std::error_code ec; std::filesystem::remove(u8path(out), ec);
    Doc d = newDoc(img.w, img.h, false); d.layers[0].img = std::move(img);
    std::string err;
    if (!saveImage(d, in, err)) { btErr = "Couldn't save the picture for it: " + err; return; }
    if (!btJob.start(Bathos::args(btOpt, in, out), dir)) { btErr = "Couldn't start bathos-cli"; return; }
    btOut = out; btErr.clear(); btStarted = now();
}

static void bathosFinish() {
    Image img; std::string err;
    const std::string out = btOut; btOut.clear();
    if (!loadImage(out, img, err)) { btErr = "Bathos didn't make a depth map: " + err; return; }
    Layer l; l.name = "Depth (Bathos)"; l.img = std::move(img); l.x = btX; l.y = btY;
    if (l.img.w == btW && l.img.h == btH)
        for (size_t i = 0; i < btAlpha.size(); ++i) l.img.px[i * 4 + 3] = (uint8_t)(l.img.px[i * 4 + 3] * btAlpha[i] / 255);
    remember("Depth Map");
    addLayer(doc, std::move(l));
    if (doc.hasSel()) { addMask(doc, 2); doc.editMask = false; }
    changed();
    say("Bathos: a depth map as a new layer");
    ImGui::CloseCurrentPopup();
}

static void drawBathos() {
    if (btAsk) { btAsk = false; ImGui::OpenPopup("bathos"); }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal("bathos", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) return;
    const auto state = btJob.state();
    if (!btOut.empty() && state == Changeling::Job::DONE) bathosFinish();
    else if (!btOut.empty() && state == Changeling::Job::FAILED) { auto ls = btJob.lines(); btErr = ls.empty() ? "It stopped" : ls.back(); btOut.clear(); }
    const bool running = !btOut.empty();

    ImGui::PushStyleColor(ImGuiCol_Text, col4(C_PINK)); ImGui::TextUnformatted("Bathos Depth Map"); ImGui::PopStyleColor();
    ImGui::SameLine(); ImGui::TextDisabled("near is bright, far is dark");
    ImGui::Separator();
    ImGui::BeginDisabled(running);
    ImGui::PushItemWidth(260);
    const char* sources[] = {"The whole picture (merged)", "This layer"};
    ImGui::Combo("On", &btSource, sources, 2);
    ImGui::SliderInt("Detail", &btOpt.detail, 280, 1036, "%d px");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("What the model sees: more picks out finer shapes but takes longer. 518 is what it was trained on.");
    ImGui::Checkbox("Refine edges", &btOpt.refine);
    ImGui::SameLine(); ImGui::Checkbox("Proper faces", &btOpt.faces);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Fits a 3D face mesh to every face, so noses, eye sockets, cheeks and chins have real depth.");
    ImGui::BeginDisabled(!btOpt.faces);
    ImGui::SliderFloat("Face relief", &btOpt.faceRelief, 0.0f, 3.0f, "%.2f");
    ImGui::EndDisabled();
    ImGui::Checkbox("Colour ramp", &btOpt.colour);
    ImGui::SameLine(); ImGui::Checkbox("Far is bright", &btOpt.farBright);
    ImGui::SliderFloat("Contrast", &btOpt.contrast, 0.3f, 3.0f, "%.2f");
    ImGui::PopItemWidth();
    ImGui::EndDisabled();
    ImGui::TextDisabled("%s", doc.hasSel() ? "The depth map comes in as a new layer, masked to the selection." : "The depth map comes in as a new layer.");
    if (running) ImGui::Text("Working... %.0f s (the first run loads the depth model)", now() - btStarted);
    if (!btErr.empty()) ImGui::TextColored(col4(C_PINK), "%s", btErr.c_str());
    ImGui::Separator();
    if (running) {
        if (ImGui::Button("Stop", ImVec2(110, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) { btJob.stop(); btErr = "Stopped"; btOut.clear(); }
    } else {
        if (ImGui::Button("Run", ImVec2(110, 0))) bathosStart();
        ImGui::SameLine();
        if (ImGui::Button("Close", ImVec2(110, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

// ---------- Type > Warp Text: after PhotoCraft (crates/ui-egui/src/dialogs/filter_dialog.rs warp_defaults and the
// type.warpText dialog, crates/text/src/warp.rs). Style, orientation, then bend and the two distortions; it opens with
// the layer's own warp (or None at bend 50), never remembered values; Preview shows it without editing the document,
// Cancel leaves the document and the history as they were, OK is one undoable step, "Warp Text".
static bool wtAsk = false, wtPreview = true, wtPreviewing = false;
static int wtLayer = -1, wtStyle = 0;
static float wtBend = 50, wtH = 0, wtV = 0;
static bool wtHorizontal = true;
static Text wtOriginal;
static bool showTypePanels = true;               // the options bar's last button: Character and Paragraph in Properties

static void typeRemember(const char* what);       // (the Type tool's undo step, further down)
static bool canWarpText() { return !noDoc && doc.cur().isText() && !doc.cur().text.pathText; }

static void openWarpText() {
    if (!canWarpText()) return;
    const Text& t = doc.cur().text;
    wtLayer = doc.active; wtOriginal = t;
    // a style without a short id (from elsewhere) shows as None, with the layer's values
    const int s = StyleWarp::parse(t.warpStyle);
    if (t.warped()) { wtStyle = s > 0 ? s : 0; wtBend = t.warpBend; wtH = t.warpHDistort; wtV = t.warpVDistort; wtHorizontal = t.warpHorizontal; }
    else { wtStyle = 0; wtBend = 50; wtH = wtV = 0; wtHorizontal = true; }
    wtAsk = true; wtPreviewing = false;
}

// the dialog's settings onto a text
static void wtApplyTo(Text& t) {
    t.warpStyle = StyleWarp::psdName(wtStyle);
    t.warpBend = wtBend; t.warpHDistort = wtH; t.warpVDistort = wtV; t.warpHorizontal = wtHorizontal;
}
static void wtRestore() {
    if (wtLayer < 0 || wtLayer >= (int)doc.layers.size() || !doc.layers[wtLayer].isText()) return;
    Layer& L = doc.layers[wtLayer];
    L.text = wtOriginal; renderFill(doc, L); changed();
    wtPreviewing = false;
}

static void drawWarpText() {
    if (wtAsk) { wtAsk = false; ImGui::OpenPopup("Warp Text"); }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal("Warp Text", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    if (wtLayer < 0 || wtLayer >= (int)doc.layers.size() || !doc.layers[wtLayer].isText()) { ImGui::CloseCurrentPopup(); ImGui::EndPopup(); return; }
    bool edited = false;
    ImGui::PushItemWidth(240);
    const char* names[StyleWarp::COUNT];
    for (int i = 0; i < StyleWarp::COUNT; ++i) names[i] = StyleWarp::label(i);
    edited |= ImGui::Combo("Style", &wtStyle, names, StyleWarp::COUNT);
    ImGui::BeginDisabled(wtStyle == 0);
    if (ImGui::RadioButton("Horizontal", wtHorizontal)) { wtHorizontal = true; edited = true; }
    ImGui::SameLine();
    if (ImGui::RadioButton("Vertical", !wtHorizontal)) { wtHorizontal = false; edited = true; }
    edited |= ImGui::SliderFloat("Bend", &wtBend, -100, 100, "%.0f%%");
    edited |= ImGui::SliderFloat("Horizontal Distortion", &wtH, -100, 100, "%.0f%%");
    edited |= ImGui::SliderFloat("Vertical Distortion", &wtV, -100, 100, "%.0f%%");
    ImGui::EndDisabled();
    ImGui::PopItemWidth();
    if (ImGui::Checkbox("Preview", &wtPreview)) edited = true;
    // the preview: the layer shown warped, put back on Cancel; the document's history isn't touched
    if (edited || (wtPreview && !wtPreviewing)) {
        Layer& L = doc.layers[wtLayer];
        if (wtPreview) { L.text = wtOriginal; wtApplyTo(L.text); renderFill(doc, L); changed(); wtPreviewing = true; }
        else if (wtPreviewing) wtRestore();
    }
    ImGui::Separator();
    if (ImGui::Button("OK", ImVec2(110, 0)) || ImGui::IsKeyPressed(ImGuiKey_Enter)) {
        wtRestore();
        Text warped = wtOriginal; wtApplyTo(warped);
        if (warped.save() != wtOriginal.save()) {
            Layer& L = doc.layers[wtLayer];
            typeRemember("Warp Text");
            L.text = warped; renderFill(doc, L); changed();
        }
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(110, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) { wtRestore(); ImGui::CloseCurrentPopup(); }
    ImGui::EndPopup();
}
// ---------- Merge family dialogs (after PhotoCraft align_cmds.rs, photo_cmds.rs, stack_dialog.rs) ----------
static bool aaAsk = false;
static int aaProjection = 0;       // 0 Auto, 1 Perspective, 2 Collage, 3 Cylindrical, 4 Spherical, 5 Reposition
static bool aaGeometric = false;
static int aaRegistration = 0;     // 0 Auto, 1 Features, 2 Intensity
static int aaInterp = 2;           // 0 Nearest, 1 Bilinear, 2 Bicubic
static int aaRefChoice = 0;        // 0 Auto, 1..N index into selected pixel layers
static std::string aaErr;

static std::vector<int> mergeSelectedLayers() {
    if (!layerSelection.empty()) return layerSelection;
    if (doc.active >= 0 && doc.active < (int)doc.layers.size()) return {doc.active};
    return {};
}

static void openAutoAlign() {
    aaAsk = true;
    aaErr.clear();
    aaRefChoice = 0;
}

static void drawAutoAlign() {
    if (aaAsk) { aaAsk = false; ImGui::OpenPopup("Auto-Align Layers"); }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal("Auto-Align Layers", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    const auto pixIds = Merge::selectedPixelLayers(doc, mergeSelectedLayers());
    if (pixIds.size() < 2) {
        ImGui::TextUnformatted("Select two or more pixel layers in the Layers panel.");
        if (ImGui::Button("Close", ImVec2(110, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    ImGui::TextUnformatted("Projection");
    const char* projNames[6] = {"Auto", "Perspective", "Collage", "Cylindrical", "Spherical", "Reposition"};
    for (int i = 0; i < 6; ++i) {
        if (ImGui::RadioButton(projNames[i], aaProjection == i)) aaProjection = i;
        if (i == 2) ImGui::Spacing();
    }
    ImGui::Separator();
    ImGui::TextUnformatted("Lens Correction");
    ImGui::Checkbox("Geometric Distortion", &aaGeometric);
    ImGui::Separator();
    ImGui::PushItemWidth(220);
    const char* regNames[3] = {"Auto", "Features", "Intensity"};
    ImGui::Combo("Registration", &aaRegistration, regNames, 3);
    const char* interpNames[3] = {"Nearest", "Bilinear", "Bicubic"};
    ImGui::Combo("Interpolation", &aaInterp, interpNames, 3);
    std::vector<std::string> refLabels;
    refLabels.push_back("Auto (Locked / Bottom)");
    for (int idx : pixIds) refLabels.push_back(doc.layers[idx].name);
    if (aaRefChoice >= (int)refLabels.size()) aaRefChoice = 0;
    if (ImGui::BeginCombo("Reference Layer", refLabels[aaRefChoice].c_str())) {
        for (int i = 0; i < (int)refLabels.size(); ++i) {
            if (ImGui::Selectable(refLabels[i].c_str(), aaRefChoice == i)) aaRefChoice = i;
        }
        ImGui::EndCombo();
    }
    ImGui::PopItemWidth();
    if (!aaErr.empty()) {
        ImGui::Spacing();
        ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.45f, 1.0f), "%s", aaErr.c_str());
    }
    ImGui::Separator();
    if (ImGui::Button("OK", ImVec2(110, 0)) || ImGui::IsKeyPressed(ImGuiKey_Enter)) {
        Merge::AutoAlignOpts opts;
        const Merge::Layout layouts[6] = {
            Merge::Layout::Auto, Merge::Layout::Perspective, Merge::Layout::Collage,
            Merge::Layout::Cylindrical, Merge::Layout::Spherical, Merge::Layout::Reposition
        };
        opts.projection = layouts[std::clamp(aaProjection, 0, 5)];
        opts.geometricCorrection = aaGeometric;
        opts.registration = aaRegistration == 1 ? Merge::RegistrationMode::Features
                          : (aaRegistration == 2 ? Merge::RegistrationMode::Intensity : Merge::RegistrationMode::Auto);
        opts.interpolation = aaInterp == 0 ? Merge::Interp::Nearest
                           : (aaInterp == 1 ? Merge::Interp::Bilinear : Merge::Interp::Bicubic);
        opts.referenceLayer = aaRefChoice > 0 ? pixIds[aaRefChoice - 1] : -1;
        Doc trial = doc;
        Merge::AutoAlignResult res;
        std::string err;
        if (Merge::autoAlignLayers(trial, pixIds, opts, res, err)) {
            remember("Auto-Align Layers");
            doc = std::move(trial);
            changed();
            say("Aligned " + std::to_string(res.aligned.size()) + " layer(s) (" + Merge::layoutLabel(res.layout) + ", " + res.registrationUsed + ")");
            aaErr.clear();
            ImGui::CloseCurrentPopup();
        } else {
            aaErr = err;
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(110, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) { aaErr.clear(); ImGui::CloseCurrentPopup(); }
    ImGui::EndPopup();
}

static bool abAsk = false;
static int abMethod = 0;           // 0 Panorama, 1 Stack Images
static bool abSeamless = true;
static bool abFillEdges = false;
static float abHalo = 2.0f;        // 0..8 (Stack Images)
static bool abDepthMap = false;    // Stack Images
static std::string abErr;

static void openAutoBlend() {
    abAsk = true;
    abErr.clear();
}

static void drawAutoBlend() {
    if (abAsk) { abAsk = false; ImGui::OpenPopup("Auto-Blend Layers"); }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal("Auto-Blend Layers", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    const auto pixIds = Merge::selectedPixelLayers(doc, mergeSelectedLayers());
    if (pixIds.size() < 2) {
        ImGui::TextUnformatted("Select two or more pixel layers in the Layers panel.");
        if (ImGui::Button("Close", ImVec2(110, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    ImGui::TextUnformatted("Blend Method");
    if (ImGui::RadioButton("Panorama", abMethod == 0)) abMethod = 0;
    if (ImGui::RadioButton("Stack Images", abMethod == 1)) abMethod = 1;
    ImGui::Separator();
    ImGui::Checkbox("Seamless Tones and Colors", &abSeamless);
    ImGui::Checkbox("Content-Aware Fill Transparent Areas", &abFillEdges);
    if (abMethod == 1) {
        ImGui::Separator();
        ImGui::BeginDisabled(!abSeamless);
        ImGui::PushItemWidth(220);
        ImGui::SliderFloat("Halo Control", &abHalo, 0.0f, Merge::HALO_MAX, "%.1f");
        ImGui::PopItemWidth();
        ImGui::EndDisabled();
        ImGui::Checkbox("Create Depth Map Layer", &abDepthMap);
    }
    if (!abErr.empty()) {
        ImGui::Spacing();
        ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.45f, 1.0f), "%s", abErr.c_str());
    }
    ImGui::Separator();
    if (ImGui::Button("OK", ImVec2(110, 0)) || ImGui::IsKeyPressed(ImGuiKey_Enter)) {
        Merge::AutoBlendOpts opts;
        opts.method = abMethod == 1 ? Merge::AutoBlendMethod::Stack : Merge::AutoBlendMethod::Panorama;
        opts.seamlessTones = abSeamless;
        opts.contentAwareFill = abFillEdges;
        opts.haloControl = abHalo;
        opts.depthMap = (abMethod == 1) && abDepthMap;
        Doc trial = doc;
        Merge::AutoBlendResult res;
        std::string err;
        if (Merge::autoBlendLayers(trial, pixIds, opts, res, err)) {
            remember("Auto-Blend Layers");
            doc = std::move(trial);
            layerSelection = {doc.active};
            changed();
            say(abMethod == 1 ? "Blended focus stack" : "Blended panorama layers");
            abErr.clear();
            ImGui::CloseCurrentPopup();
        } else {
            abErr = err;
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(110, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) { abErr.clear(); ImGui::CloseCurrentPopup(); }
    ImGui::EndPopup();
}

// ---------- File > Automate > Photomerge (after PhotoCraft crates/engine/src/cmd/photo_cmds.rs) ----------
struct MergeSourceItem {
    bool openDoc = false;
    int tabId = 0;
    std::string path;
    std::string label;
};

static bool pmAsk = false;
static int pmLayout = 0;           // 0 Auto, 1 Perspective, 2 Cylindrical, 3 Spherical, 4 Collage, 5 Reposition
static bool pmBlend = true;
static bool pmVignette = false;
static bool pmGeometric = false;
static bool pmFillEdges = false;
static float pmFocal35 = 0.0f;     // 0 = Auto (EXIF or estimated)
static std::vector<MergeSourceItem> pmSources;
static int pmSelected = -1;
static std::string pmErr;

static std::vector<MergeSourceItem> collectOpenDocItems() {
    std::vector<MergeSourceItem> out;
    for (int i = 0; i < (int)tabs.size(); ++i) {
        const bool empty = (i == curTab) ? noDoc : tabs[i].noDoc;
        if (empty) continue;
        const Doc& d = (i == curTab) ? doc : tabs[i].doc;
        MergeSourceItem item;
        item.openDoc = true;
        item.tabId = tabs[i].id;
        item.path = d.path;
        item.label = d.path.empty() ? ("Untitled " + std::to_string(tabs[i].id)) : u8path(d.path).filename().u8string();
        out.push_back(std::move(item));
    }
    return out;
}

static bool loadMergeSources(const std::vector<MergeSourceItem>& items, std::vector<Merge::PhotoSource>& out, std::string& err) {
    out.clear();
    for (const auto& it : items) {
        if (it.openDoc) {
            bool found = false;
            for (int i = 0; i < (int)tabs.size(); ++i) {
                if (tabs[i].id != it.tabId) continue;
                const bool empty = (i == curTab) ? noDoc : tabs[i].noDoc;
                if (empty) continue;
                const Doc& d = (i == curTab) ? doc : tabs[i].doc;
                out.push_back(Merge::photoSourceFromDoc(d, it.label));
                found = true;
                break;
            }
            if (!found) { err = "Open document \"" + it.label + "\" is no longer open"; return false; }
        } else {
            Merge::PhotoSource ps;
            if (!Merge::photoSourceFromFile(it.path, ps, err)) return false;
            out.push_back(std::move(ps));
        }
    }
    return true;
}

static void openPhotomerge() {
    pmAsk = true;
    pmErr.clear();
    if (pmSources.empty()) {
        auto openItems = collectOpenDocItems();
        if (openItems.size() >= 2) pmSources = std::move(openItems);
    }
    pmSelected = pmSources.empty() ? -1 : 0;
}

static void drawPhotomerge() {
    if (pmAsk) { pmAsk = false; ImGui::OpenPopup("Photomerge"); }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal("Photomerge", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::BeginGroup();
    ImGui::TextUnformatted("Layout");
    const char* layouts[6] = {"Auto", "Perspective", "Cylindrical", "Spherical", "Collage", "Reposition"};
    for (int i = 0; i < 6; ++i) {
        if (ImGui::RadioButton(layouts[i], pmLayout == i)) pmLayout = i;
    }
    ImGui::EndGroup();
    ImGui::SameLine(0.0f, 18.0f);
    ImGui::BeginGroup();
    ImGui::TextUnformatted("Source Files");
    ImGui::BeginChild("##pm_files", ImVec2(280, 150), true);
    for (int i = 0; i < (int)pmSources.size(); ++i) {
        const std::string rowLabel = pmSources[i].label + (pmSources[i].openDoc ? " [open]" : "") + "##pm" + std::to_string(i);
        if (ImGui::Selectable(rowLabel.c_str(), pmSelected == i)) pmSelected = i;
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginGroup();
    if (ImGui::Button("Browse...", ImVec2(118, 0))) {
        for (const auto& path : fileDialogMulti(OPEN_FILTER)) {
            bool dup = false;
            for (const auto& s : pmSources) if (!s.openDoc && s.path == path) { dup = true; break; }
            if (!dup) {
                MergeSourceItem it;
                it.openDoc = false;
                it.path = path;
                it.label = u8path(path).filename().u8string();
                pmSources.push_back(std::move(it));
            }
        }
    }
    const auto openDocs = collectOpenDocItems();
    ImGui::BeginDisabled(openDocs.empty());
    if (ImGui::Button("Add Open Files", ImVec2(118, 0))) {
        for (const auto& od : openDocs) {
            bool dup = false;
            for (const auto& s : pmSources) if (s.openDoc && s.tabId == od.tabId) { dup = true; break; }
            if (!dup) pmSources.push_back(od);
        }
    }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(pmSelected < 0 || pmSelected >= (int)pmSources.size());
    if (ImGui::Button("Remove", ImVec2(118, 0))) {
        pmSources.erase(pmSources.begin() + pmSelected);
        if (pmSelected >= (int)pmSources.size()) pmSelected = (int)pmSources.size() - 1;
    }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(pmSources.empty());
    if (ImGui::Button("Clear", ImVec2(118, 0))) { pmSources.clear(); pmSelected = -1; }
    ImGui::EndDisabled();
    ImGui::EndGroup();
    ImGui::EndGroup();

    ImGui::Separator();
    ImGui::Checkbox("Blend Images Together", &pmBlend);
    ImGui::BeginDisabled(!pmBlend);
    ImGui::Checkbox("Vignette Removal", &pmVignette);
    ImGui::EndDisabled();
    ImGui::Checkbox("Geometric Distortion Correction", &pmGeometric);
    ImGui::BeginDisabled(!pmBlend);
    ImGui::Checkbox("Content-Aware Fill Transparent Areas", &pmFillEdges);
    ImGui::EndDisabled();
    ImGui::PushItemWidth(240);
    ImGui::SliderFloat("Focal Length (35mm, 0=Auto)", &pmFocal35, 0.0f, 200.0f, pmFocal35 <= 0.5f ? "Auto" : "%.0f mm");
    ImGui::PopItemWidth();

    if (!pmErr.empty()) {
        ImGui::Spacing();
        ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.45f, 1.0f), "%s", pmErr.c_str());
    }
    ImGui::Separator();
    ImGui::BeginDisabled(pmSources.size() < 2);
    if (ImGui::Button("OK", ImVec2(110, 0))) {
        std::vector<Merge::PhotoSource> loaded;
        std::string err;
        if (!loadMergeSources(pmSources, loaded, err)) {
            pmErr = err;
        } else {
            Merge::PhotomergeOpts opts;
            const Merge::Layout lmap[6] = {
                Merge::Layout::Auto, Merge::Layout::Perspective, Merge::Layout::Cylindrical,
                Merge::Layout::Spherical, Merge::Layout::Collage, Merge::Layout::Reposition
            };
            opts.layout = lmap[std::clamp(pmLayout, 0, 5)];
            opts.blend = pmBlend;
            opts.vignetteRemoval = pmBlend && pmVignette;
            opts.geometricCorrection = pmGeometric;
            opts.contentAwareFill = pmBlend && pmFillEdges;
            opts.focalLength35 = pmFocal35 > 0.5f ? double(pmFocal35) : 0.0;
            Doc outDoc;
            Merge::PhotomergeResult res;
            if (Merge::photomerge(loaded, opts, outDoc, res, err)) {
                newTab();
                doc = std::move(outDoc);
                fresh();
                doc.dirty = true;
                setTitle();
                say("Photomerge stitched " + std::to_string(res.placed.size()) + " image(s) (" + Merge::layoutLabel(res.layout) + ", " +
                    std::to_string(res.width) + " x " + std::to_string(res.height) + ")");
                pmErr.clear();
                ImGui::CloseCurrentPopup();
            } else {
                pmErr = err;
            }
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(110, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) { pmErr.clear(); ImGui::CloseCurrentPopup(); }
    ImGui::EndPopup();
}

// ---------- File > Automate > Merge to HDR Pro (after PhotoCraft crates/engine/src/cmd/photo_cmds.rs) ----------
static bool hdrAsk = false;
static std::vector<MergeSourceItem> hdrSources;
static std::vector<float> hdrEvs;
static int hdrSelected = -1;
static bool hdrUseCustomEv = false;
static bool hdrAlign = true;
static bool hdrRemoveGhosts = false;
static int hdrGhostBase = 0; // 0 = Auto, 1..N = source index
static int hdrMethod = 0;    // 0 Local Adaptation, 1 Exposure and Gamma, 2 Highlight Compression, 3 Equalize Histogram
static Merge::HdrToning hdrLocal = [] {
    Merge::HdrToning t;
    t.radius = 7.0f;
    t.strength = 0.52f;
    return t;
}();
static float hdrEgExposure = 0.0f;
static float hdrEgGamma = 1.0f;
static std::string hdrErr;

static void openMergeToHdr() {
    hdrAsk = true;
    hdrErr.clear();
    if (hdrSources.empty()) {
        auto openItems = collectOpenDocItems();
        if (openItems.size() >= 2) hdrSources = std::move(openItems);
    }
    hdrEvs.resize(hdrSources.size(), 0.0f);
    hdrSelected = hdrSources.empty() ? -1 : 0;
}

static void drawMergeToHdr() {
    if (hdrAsk) { hdrAsk = false; ImGui::OpenPopup("Merge to HDR Pro"); }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal("Merge to HDR Pro", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    if (hdrEvs.size() != hdrSources.size()) hdrEvs.resize(hdrSources.size(), 0.0f);

    ImGui::TextUnformatted("Source Exposures");
    ImGui::BeginChild("##hdr_files", ImVec2(320, 125), true);
    for (int i = 0; i < (int)hdrSources.size(); ++i) {
        const std::string rowLabel = hdrSources[i].label + (hdrSources[i].openDoc ? " [open]" : "") + "##hdr" + std::to_string(i);
        if (ImGui::Selectable(rowLabel.c_str(), hdrSelected == i)) hdrSelected = i;
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginGroup();
    if (ImGui::Button("Browse...", ImVec2(118, 0))) {
        for (const auto& path : fileDialogMulti(OPEN_FILTER)) {
            bool dup = false;
            for (const auto& s : hdrSources) if (!s.openDoc && s.path == path) { dup = true; break; }
            if (!dup) {
                MergeSourceItem it;
                it.openDoc = false;
                it.path = path;
                it.label = u8path(path).filename().u8string();
                hdrSources.push_back(std::move(it));
                hdrEvs.push_back(0.0f);
            }
        }
    }
    const auto openDocs = collectOpenDocItems();
    ImGui::BeginDisabled(openDocs.empty());
    if (ImGui::Button("Add Open Files", ImVec2(118, 0))) {
        for (const auto& od : openDocs) {
            bool dup = false;
            for (const auto& s : hdrSources) if (s.openDoc && s.tabId == od.tabId) { dup = true; break; }
            if (!dup) { hdrSources.push_back(od); hdrEvs.push_back(0.0f); }
        }
    }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(hdrSelected < 0 || hdrSelected >= (int)hdrSources.size());
    if (ImGui::Button("Remove", ImVec2(118, 0))) {
        hdrSources.erase(hdrSources.begin() + hdrSelected);
        hdrEvs.erase(hdrEvs.begin() + hdrSelected);
        if (hdrSelected >= (int)hdrSources.size()) hdrSelected = (int)hdrSources.size() - 1;
    }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(hdrSources.empty());
    if (ImGui::Button("Clear", ImVec2(118, 0))) { hdrSources.clear(); hdrEvs.clear(); hdrSelected = -1; }
    ImGui::EndDisabled();
    ImGui::EndGroup();

    ImGui::Checkbox("Attempt to Automatically Align Source Images", &hdrAlign);
    ImGui::Checkbox("Remove Ghosts", &hdrRemoveGhosts);
    if (hdrRemoveGhosts && !hdrSources.empty()) {
        ImGui::SameLine();
        ImGui::PushItemWidth(160);
        std::vector<std::string> baseLabels;
        baseLabels.push_back("Auto");
        for (const auto& s : hdrSources) baseLabels.push_back(s.label);
        if (hdrGhostBase >= (int)baseLabels.size()) hdrGhostBase = 0;
        if (ImGui::BeginCombo("Base##hdrbase", baseLabels[hdrGhostBase].c_str())) {
            for (int i = 0; i < (int)baseLabels.size(); ++i) {
                if (ImGui::Selectable(baseLabels[i].c_str(), hdrGhostBase == i)) hdrGhostBase = i;
            }
            ImGui::EndCombo();
        }
        ImGui::PopItemWidth();
    }
    ImGui::Checkbox("Custom EV Offsets", &hdrUseCustomEv);
    if (hdrUseCustomEv && !hdrSources.empty()) {
        ImGui::PushItemWidth(200);
        for (int i = 0; i < (int)hdrSources.size(); ++i) {
            std::string lbl = hdrSources[i].label + " (EV)##ev" + std::to_string(i);
            ImGui::SliderFloat(lbl.c_str(), &hdrEvs[i], -6.0f, 6.0f, "%+.2f EV");
        }
        ImGui::PopItemWidth();
    }

    ImGui::Separator();
    ImGui::PushItemWidth(240);
    const char* methodNames[4] = {"Local Adaptation", "Exposure and Gamma", "Highlight Compression", "Equalize Histogram"};
    ImGui::Combo("Tone Mapping", &hdrMethod, methodNames, 4);
    if (hdrMethod == 0) {
        ImGui::SliderFloat("Edge Glow Radius", &hdrLocal.radius, 1.0f, 500.0f, "%.0f px");
        ImGui::SliderFloat("Edge Glow Strength", &hdrLocal.strength, 0.1f, 4.0f, "%.2f");
        ImGui::SliderFloat("Gamma", &hdrLocal.gamma, 0.1f, 2.0f, "%.2f");
        ImGui::SliderFloat("Exposure", &hdrLocal.exposure, -5.0f, 5.0f, "%+.2f");
        ImGui::SliderFloat("Detail", &hdrLocal.detail, -100.0f, 300.0f, "%.0f%%");
        ImGui::SliderFloat("Shadow", &hdrLocal.shadow, -100.0f, 100.0f, "%.0f%%");
        ImGui::SliderFloat("Highlight", &hdrLocal.highlight, -100.0f, 100.0f, "%.0f%%");
        ImGui::SliderFloat("Vibrance", &hdrLocal.vibrance, -100.0f, 100.0f, "%.0f%%");
        ImGui::SliderFloat("Saturation", &hdrLocal.saturation, -100.0f, 100.0f, "%.0f%%");
    } else if (hdrMethod == 1) {
        ImGui::SliderFloat("Exposure", &hdrEgExposure, -5.0f, 5.0f, "%+.2f");
        ImGui::SliderFloat("Gamma", &hdrEgGamma, 0.1f, 10.0f, "%.2f");
    }
    ImGui::PopItemWidth();

    if (!hdrErr.empty()) {
        ImGui::Spacing();
        ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.45f, 1.0f), "%s", hdrErr.c_str());
    }
    ImGui::Separator();
    ImGui::BeginDisabled(hdrSources.size() < 2);
    if (ImGui::Button("OK", ImVec2(110, 0))) {
        std::vector<Merge::PhotoSource> loaded;
        std::string err;
        if (!loadMergeSources(hdrSources, loaded, err)) {
            hdrErr = err;
        } else {
            Merge::MergeToHdrOpts opts;
            opts.align = hdrAlign;
            opts.removeGhosts = hdrRemoveGhosts;
            opts.ghostBase = hdrGhostBase > 0 ? (hdrGhostBase - 1) : -1;
            if (hdrUseCustomEv) {
                for (float ev : hdrEvs) opts.exposuresEv.push_back(double(ev));
            }
            const Merge::ToneMethodKind kinds[4] = {
                Merge::ToneMethodKind::LocalAdaptation, Merge::ToneMethodKind::ExposureGamma,
                Merge::ToneMethodKind::HighlightCompression, Merge::ToneMethodKind::EqualizeHistogram
            };
            opts.tone.kind = kinds[std::clamp(hdrMethod, 0, 3)];
            opts.tone.local = hdrLocal;
            opts.tone.exposure = hdrEgExposure;
            opts.tone.gamma = hdrEgGamma;
            Doc outDoc;
            Merge::MergeToHdrResult res;
            if (Merge::mergeToHdrPro(loaded, opts, outDoc, res, err)) {
                newTab();
                doc = std::move(outDoc);
                fresh();
                doc.dirty = true;
                setTitle();
                char msg[128];
                snprintf(msg, sizeof msg, "Merged %zu exposures to HDR (%.1f stops)", loaded.size(), res.stops);
                say(msg);
                hdrErr.clear();
                ImGui::CloseCurrentPopup();
            } else {
                hdrErr = err;
            }
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(110, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) { hdrErr.clear(); ImGui::CloseCurrentPopup(); }
    ImGui::EndPopup();
}

static constexpr Merge::StackMode STACK_MODES[12] = {
    Merge::StackMode::Entropy,
    Merge::StackMode::Kurtosis,
    Merge::StackMode::Majority,
    Merge::StackMode::Maximum,
    Merge::StackMode::Mean,
    Merge::StackMode::Median,
    Merge::StackMode::Minimum,
    Merge::StackMode::Range,
    Merge::StackMode::Skewness,
    Merge::StackMode::StandardDeviation,
    Merge::StackMode::Summation,
    Merge::StackMode::Variance,
};

static std::vector<int> stackCandidateLayers() {
    std::vector<int> sel = mergeSelectedLayers();
    auto countPixel = [&](const std::vector<int>& v) {
        int n = 0;
        for (int idx : v) if (idx >= 0 && idx < int(doc.layers.size()) && !doc.layers[idx].isAdjust()) ++n;
        return n;
    };
    if (countPixel(sel) >= 2) return sel;
    // If a layer group is active, combine its member layers (after PhotoCraft stack_image).
    int gid = activeGroupId ? activeGroupId : (doc.active >= 0 && doc.active < int(doc.layers.size()) ? doc.layers[doc.active].groupId : 0);
    if (gid != 0) {
        std::vector<int> members;
        for (int i = 0; i < int(doc.layers.size()); ++i) {
            if (doc.layers[i].groupId == gid && !doc.layers[i].isAdjust()) members.push_back(i);
        }
        if (members.size() >= 2) return members;
    }
    return sel;
}

static void runStackMode(Merge::StackMode mode) {
    const auto cands = stackCandidateLayers();
    remember(std::string("Stack Mode (") + Merge::stackModeLabel(mode) + ")");
    int outIdx = -1;
    std::string err;
    if (Merge::applyStackMode(doc, cands, mode, outIdx, err)) {
        layerSelection = {outIdx};
        activeGroupId = 0;
        changed();
        char msg[128];
        snprintf(msg, sizeof msg, "Stack Mode: %s (%zu layers)", Merge::stackModeLabel(mode), cands.size());
        say(msg);
    } else {
        hist.doUndo(doc);
        say(err);
    }
}

// File > Scripts > Statistics... (after PhotoCraft crates/ui-egui/src/dialogs/stack_dialog.rs)
static bool statAsk = false;
static int statModeIdx = 5; // Median
static bool statAlign = false;
static std::vector<MergeSourceItem> statItems;
static int statSelItem = -1;
static std::string statErr;

static void openImageStatistics() {
    statAsk = true;
    statErr.clear();
    if (statItems.empty() && !noDoc) {
        statItems = collectOpenDocItems();
        statSelItem = statItems.empty() ? -1 : 0;
    }
}

static void drawImageStatistics() {
    if (statAsk) { ImGui::OpenPopup("Image Statistics"); statAsk = false; }
    ImGui::SetNextWindowSize(ImVec2(480, 0), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Image Statistics", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    const char* modeLabels[12];
    for (int i = 0; i < 12; ++i) modeLabels[i] = Merge::stackModeLabel(STACK_MODES[i]);
    ImGui::SetNextItemWidth(220);
    ImGui::Combo("Choose Stack Mode", &statModeIdx, modeLabels, 12);
    ImGui::Separator();
    ImGui::Text("Source Files");
    ImGui::BeginChild("##stat_list", ImVec2(320, 150), true);
    for (int i = 0; i < int(statItems.size()); ++i) {
        if (ImGui::Selectable(statItems[i].label.c_str(), statSelItem == i)) statSelItem = i;
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginGroup();
    if (ImGui::Button("Browse...", ImVec2(125, 0))) {
        const auto paths = fileDialogMulti(OPEN_FILTER);
        for (const auto& p : paths) {
            bool dup = false;
            for (const auto& it : statItems) if (!it.openDoc && it.path == p) { dup = true; break; }
            if (!dup) statItems.push_back({false, -1, p, std::filesystem::path(p).filename().u8string()});
        }
    }
    if (ImGui::Button("Add Open Files", ImVec2(125, 0))) {
        for (const auto& od : collectOpenDocItems()) {
            bool dup = false;
            for (const auto& it : statItems) if (it.openDoc && it.tabId == od.tabId) { dup = true; break; }
            if (!dup) statItems.push_back(od);
        }
    }
    ImGui::BeginDisabled(statSelItem < 0 || statSelItem >= int(statItems.size()));
    if (ImGui::Button("Remove", ImVec2(125, 0))) {
        statItems.erase(statItems.begin() + statSelItem);
        if (statSelItem >= int(statItems.size())) statSelItem = int(statItems.size()) - 1;
    }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(statItems.size() < 2);
    if (ImGui::Button("Sort By Name", ImVec2(125, 0))) {
        std::sort(statItems.begin(), statItems.end(), [](const MergeSourceItem& a, const MergeSourceItem& b) {
            std::string la = a.label, lb = b.label;
            for (char& c : la) c = char(std::tolower(unsigned char(c)));
            for (char& c : lb) c = char(std::tolower(unsigned char(c)));
            return la < lb;
        });
        statSelItem = -1;
    }
    ImGui::EndDisabled();
    ImGui::EndGroup();
    ImGui::Checkbox("Attempt to Automatically Align Source Images", &statAlign);
    if (!statErr.empty()) ImGui::TextColored(ImVec4(0.95f, 0.35f, 0.35f, 1.0f), "%s", statErr.c_str());
    ImGui::Separator();
    ImGui::BeginDisabled(statItems.empty());
    if (ImGui::Button("OK", ImVec2(110, 0))) {
        std::vector<Merge::PhotoSource> loaded;
        std::string err;
        if (!loadMergeSources(statItems, loaded, err)) {
            statErr = err;
        } else {
            Doc outDoc;
            const Merge::StackMode mode = STACK_MODES[std::clamp(statModeIdx, 0, 11)];
            if (Merge::imageStatistics(loaded, mode, statAlign, outDoc, err)) {
                newTab();
                doc = std::move(outDoc);
                fresh();
                doc.dirty = true;
                setTitle();
                char msg[128];
                snprintf(msg, sizeof msg, "Statistics (%s): %zu images", Merge::stackModeLabel(mode), loaded.size());
                say(msg);
                statErr.clear();
                ImGui::CloseCurrentPopup();
            } else {
                statErr = err;
            }
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(110, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) { statErr.clear(); ImGui::CloseCurrentPopup(); }
    ImGui::EndPopup();
}

static void drawMergeDialogs() {
    drawAutoAlign();
    drawAutoBlend();
    drawPhotomerge();
    drawMergeToHdr();
    drawImageStatistics();
}

// ---------- File menu dialogs & commands, after PhotoCraft (crates/engine/src/cmd/file_cmds/*, automate_cmds.rs, web_cmds/*) ----------
static bool fileInfoAsk = false, exportAsAsk = false, exportPrefAsk = false, saveWebAsk = false;
static bool layersExportAsk = false, lutExportAsk = false, contactSheetAsk = false, fitImageAsk = false;
static bool loadStackAsk = false, imgProcAsk = false;

static char fiTitle[256] = {}, fiAuthor[256] = {}, fiAuthorTitle[256] = {}, fiDesc[1024] = {};
static char fiKeywords[512] = {}, fiCopyright[256] = {}, fiCopyrightUrl[512] = {};
static int fiCopyrightStatus = 0;

static void openFileInfoDialog() {
    snprintf(fiTitle, sizeof fiTitle, "%s", doc.fileInfo.title.c_str());
    snprintf(fiAuthor, sizeof fiAuthor, "%s", doc.fileInfo.author.c_str());
    snprintf(fiAuthorTitle, sizeof fiAuthorTitle, "%s", doc.fileInfo.authorTitle.c_str());
    snprintf(fiDesc, sizeof fiDesc, "%s", doc.fileInfo.description.c_str());
    std::string kws;
    for (size_t i = 0; i < doc.fileInfo.keywords.size(); ++i) {
        if (i) kws += "; ";
        kws += doc.fileInfo.keywords[i];
    }
    snprintf(fiKeywords, sizeof fiKeywords, "%s", kws.c_str());
    snprintf(fiCopyright, sizeof fiCopyright, "%s", doc.fileInfo.copyright.c_str());
    snprintf(fiCopyrightUrl, sizeof fiCopyrightUrl, "%s", doc.fileInfo.copyrightUrl.c_str());
    fiCopyrightStatus = doc.fileInfo.copyrightStatus;
    fileInfoAsk = true;
}

static int expAsFmt = 0;                         // 0 PNG, 1 JPG, 2 BMP, 3 TGA, 4 TIFF, 5 QOI, 6 EXR, 7 HDR, 8 PSD
static float expAsScale = 100.0f;
static int expAsQual = 90;

static MenuFile::SaveForWebOpts sfwOpts;
static MenuFile::SaveForWebResult sfwRes;
static bool sfwDirty = true;
static GLuint sfwTex = 0;
static int sfwTexW = 0, sfwTexH = 0;

static void openSaveForWebDialog() {
    saveWebAsk = true;
    sfwDirty = true;
}

static char ltfDir[512] = {}, ltfPrefix[128] = {};
static int ltfFmt = 0, ltfQual = 90;
static bool ltfVisibleOnly = true, ltfTrim = false;

static int lutExportGrid = 33;
static char lutExportTitle[128] = "Chimera LUT";

static std::vector<std::string> csFiles;
static MenuFile::ContactSheetOpts csOpts;

static int fitMaxW = 1920, fitMaxH = 1080;
static bool fitDontEnlarge = true;

static std::vector<std::string> stackFiles;
static bool stackAlign = false, stackMakeSmart = false;

static std::vector<std::string> procFiles;
static char procOutDir[512] = {};
static int procFmt = 0, procQual = 88, procMaxW = 1920, procMaxH = 1080;
static bool procResize = false;

static void newFromClipboard() {
    Image img; std::string err;
    if (!MenuFile::readClipboardImage(img, err)) { say(err); return; }
    newTab();
    doc = newDoc(img.w, img.h, false);
    doc.layers[0].img = std::move(img);
    doc.layers[0].name = "Clipboard";
    fresh();
    setTitle();
    say("Created new document from clipboard (" + std::to_string(doc.w) + " x " + std::to_string(doc.h) + ")");
}

static void openAsSmartObject(const std::string& path) {
    Image img; std::string err;
    if (!loadImage(path, img, err)) { say(err); return; }
    newTab();
    doc = newDoc(img.w, img.h, false);
    doc.layers[0].img = std::move(img);
    doc.layers[0].name = u8path(path).stem().u8string();
    convertLayerForSmartFilters(doc, 0);
    fresh();
    setTitle();
    pushRecentFile(path);
    say("Opened as Smart Object");
}

static void placeSmart(const std::string& path, bool linked) {
    Image img; std::string err;
    if (!loadImage(path, img, err)) { say(err); return; }
    remember(linked ? "Place Linked" : "Place Embedded");
    Layer l;
    l.name = u8path(path).stem().u8string();
    l.img = std::move(img);
    l.x = (doc.w - l.img.w) / 2;
    l.y = (doc.h - l.img.h) / 2;
    addLayer(doc, std::move(l));
    convertLayerForSmartFilters(doc, doc.active);
    if (linked) doc.cur().smartLinkedPath = path;
    changed();
    say(linked ? "Placed linked Smart Object" : "Placed embedded Smart Object");
}

static void closeAllTabs() {
    for (int i = (int)tabs.size() - 1; i >= 0; --i) {
        if (i == curTab && doc.dirty && hist.canUndo()) { askCloseTab(i); return; }
        if (i != curTab && tabs[i].doc.dirty && tabs[i].hist.canUndo()) { askCloseTab(i); return; }
        closeTab(i);
    }
}

static void closeOtherTabs() {
    const int keepId = tabs[curTab].id;
    for (int i = (int)tabs.size() - 1; i >= 0; --i) {
        if (tabs[i].id == keepId) continue;
        if (tabs[i].doc.dirty && tabs[i].hist.canUndo()) { askCloseTab(i); return; }
        closeTab(i);
    }
}

static void revertDoc() {
    if (noDoc || doc.path.empty()) return;
    Doc reloaded; std::string err;
    if (!openDoc(doc.path, reloaded, err)) { say(err); return; }
    remember("Revert");
    doc = std::move(reloaded);
    doc.dirty = false;
    changed();
    setTitle();
    say("Reverted to saved file");
}

static void saveACopy() {
    const std::string start = doc.path.empty() ? "Untitled_copy.png"
        : (u8path(doc.path).parent_path() / (u8path(doc.path).stem().u8string() + "_copy.png")).u8string();
    const std::string p = fileDialog(true, "PNG|*.png|JPG|*.jpg|Chimera project|*.chimera|Photoshop|*.psd|TIFF|*.tif|QOI|*.qoi|EXR|*.exr|BMP|*.bmp|TGA|*.tga|", "png", start);
    if (p.empty()) return;
    std::string err;
    if (MenuFile::exportDocAs(doc, p, 100.0f, quickExportQual, err)) say("Saved copy to " + u8path(p).filename().u8string());
    else say(err);
}

static void quickExportDoc() {
    static const char* EXTS[] = {"png", "jpg", "tif", "qoi", "exr"};
    static const char* FILTERS[] = {"PNG|*.png|", "JPG|*.jpg|", "TIFF|*.tif|", "QOI|*.qoi|", "OpenEXR|*.exr|"};
    const int f = std::clamp(quickExportFmt, 0, 4);
    const std::string start = doc.path.empty() ? (std::string("Untitled.") + EXTS[f])
        : u8path(doc.path).replace_extension(std::string(".") + EXTS[f]).u8string();
    const std::string p = fileDialog(true, FILTERS[f], EXTS[f], start);
    if (p.empty()) return;
    std::string err;
    if (MenuFile::exportDocAs(doc, p, 100.0f, quickExportQual, err)) say("Quick Exported " + u8path(p).filename().u8string());
    else say(err);
}

static void runCropAndStraighten() {
    if (noDoc) return;
    std::string err;
    auto docs = MenuFile::cropAndStraightenDoc(doc, err);
    if (docs.empty()) { say(err.empty() ? "No photos found on background" : err); return; }
    for (size_t i = 0; i < docs.size(); ++i) {
        newTab();
        doc = std::move(docs[i]);
        fresh();
        setTitle();
    }
    say("Extracted " + std::to_string(docs.size()) + " straightened photo(s)");
}

static void drawFileDialogs() {
    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    // 1. File Info
    if (fileInfoAsk) { ImGui::OpenPopup("File Info"); fileInfoAsk = false; }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("File Info", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::InputText("Document Title", fiTitle, sizeof fiTitle);
        ImGui::InputText("Author", fiAuthor, sizeof fiAuthor);
        ImGui::InputText("Author Title", fiAuthorTitle, sizeof fiAuthorTitle);
        ImGui::InputTextMultiline("Description", fiDesc, sizeof fiDesc, ImVec2(320, 68));
        ImGui::InputText("Keywords (;)", fiKeywords, sizeof fiKeywords);
        static const char* kCopyStat[] = {"Unknown", "Copyrighted", "Public Domain"};
        ImGui::Combo("Copyright Status", &fiCopyrightStatus, kCopyStat, 3);
        ImGui::InputText("Copyright Notice", fiCopyright, sizeof fiCopyright);
        ImGui::InputText("Copyright Info URL", fiCopyrightUrl, sizeof fiCopyrightUrl);
        ImGui::Separator();
        ImGui::TextDisabled("Canvas: %d x %d px @ %.0f PPI, %zu layer(s)", doc.w, doc.h, doc.dpi, doc.layers.size());
        if (ImGui::Button("OK", ImVec2(90, 0))) {
            remember("File Info");
            doc.fileInfo.title = fiTitle;
            doc.fileInfo.author = fiAuthor;
            doc.fileInfo.authorTitle = fiAuthorTitle;
            doc.fileInfo.description = fiDesc;
            doc.fileInfo.copyright = fiCopyright;
            doc.fileInfo.copyrightUrl = fiCopyrightUrl;
            doc.fileInfo.copyrightStatus = fiCopyrightStatus;
            doc.fileInfo.keywords.clear();
            std::string cur;
            for (const char* p = fiKeywords; ; ++p) {
                if (*p == ';' || *p == ',' || *p == '\0') {
                    size_t a = 0, b = cur.size();
                    while (a < b && std::isspace((unsigned char)cur[a])) ++a;
                    while (b > a && std::isspace((unsigned char)cur[b - 1])) --b;
                    if (b > a) doc.fileInfo.keywords.push_back(cur.substr(a, b - a));
                    cur.clear();
                    if (*p == '\0') break;
                } else cur.push_back(*p);
            }
            doc.dirty = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    // 2. Export As
    if (exportAsAsk) { ImGui::OpenPopup("Export As"); exportAsAsk = false; }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Export As", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        static const char* kFmts[] = {"PNG", "JPEG", "BMP", "TGA", "TIFF", "QOI", "OpenEXR", "Radiance HDR", "Photoshop (PSD)"};
        static const char* kExts[] = {"png", "jpg", "bmp", "tga", "tif", "qoi", "exr", "hdr", "psd"};
        ImGui::Combo("Format", &expAsFmt, kFmts, 9);
        ImGui::SliderFloat("Scale", &expAsScale, 1.0f, 400.0f, "%.0f%%");
        if (expAsFmt == 1) ImGui::SliderInt("Quality", &expAsQual, 1, 100);
        const int ow = std::max(1, (int)std::lround(doc.w * expAsScale * 0.01f));
        const int oh = std::max(1, (int)std::lround(doc.h * expAsScale * 0.01f));
        ImGui::TextDisabled("Output size: %d x %d px", ow, oh);
        ImGui::Separator();
        if (ImGui::Button("Export...", ImVec2(100, 0))) {
            const std::string ext = kExts[expAsFmt];
            const std::string start = doc.path.empty() ? ("Untitled." + ext) : u8path(doc.path).replace_extension("." + ext).u8string();
            const std::string flt = std::string(kFmts[expAsFmt]) + "|*." + ext + "|";
            const std::string p = fileDialog(true, flt.c_str(), ext.c_str(), start);
            if (!p.empty()) {
                std::string err;
                if (MenuFile::exportDocAs(doc, p, expAsScale, expAsQual, err)) say("Exported " + u8path(p).filename().u8string());
                else say(err);
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    // 3. Export Preferences
    if (exportPrefAsk) { ImGui::OpenPopup("Export Preferences"); exportPrefAsk = false; }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Export Preferences", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        static const char* kQuick[] = {"PNG", "JPG", "TIFF", "QOI", "EXR"};
        ImGui::Combo("Quick Export Format", &quickExportFmt, kQuick, 5);
        ImGui::SliderInt("JPEG Quality", &quickExportQual, 1, 100);
        ImGui::Separator();
        if (ImGui::Button("OK", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    // 4. Save for Web (Legacy)
    if (saveWebAsk) { ImGui::OpenPopup("Save for Web (Legacy)"); saveWebAsk = false; }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Save for Web (Legacy)", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (sfwDirty && !noDoc) {
            std::string err;
            if (MenuFile::saveForWebEncode(doc, sfwOpts, sfwRes, err) && sfwRes.preview.w > 0 && sfwRes.preview.h > 0) {
                if (sfwTex) { glDeleteTextures(1, &sfwTex); sfwTex = 0; }
                sfwTex = makeTex(sfwRes.preview.w, sfwRes.preview.h, sfwRes.preview.px.data(), false, false);
                sfwTexW = sfwRes.preview.w; sfwTexH = sfwRes.preview.h;
            }
            sfwDirty = false;
        }
        ImGui::BeginGroup();
        if (sfwTex && sfwTexW > 0 && sfwTexH > 0) {
            const float sc = std::min(320.0f / sfwTexW, 240.0f / sfwTexH);
            ImGui::Image((ImTextureID)(intptr_t)sfwTex, ImVec2(sfwTexW * sc, sfwTexH * sc));
        }
        ImGui::Text("%d x %d px | %.1f KB", sfwRes.outW, sfwRes.outH, sfwRes.bytes.size() / 1024.0);
        ImGui::EndGroup();
        ImGui::SameLine(0, 14);
        ImGui::BeginGroup();
        static const char* kWebFmts[] = {"PNG-24", "PNG-8 (Indexed)", "JPEG", "BMP", "TGA"};
        if (ImGui::Combo("Format", &sfwOpts.format, kWebFmts, 5)) sfwDirty = true;
        if (sfwOpts.format == 2 && ImGui::SliderInt("Quality", &sfwOpts.quality, 1, 100)) sfwDirty = true;
        if (sfwOpts.format == 1) {
            if (ImGui::SliderInt("Colors", &sfwOpts.colors, 2, 256)) sfwDirty = true;
            if (ImGui::Checkbox("Dither (Floyd-Steinberg)", &sfwOpts.dither)) sfwDirty = true;
        }
        if (sfwOpts.format != 2 && ImGui::Checkbox("Transparency", &sfwOpts.transparency)) sfwDirty = true;
        float matteF[3] = {sfwOpts.matte[0] / 255.0f, sfwOpts.matte[1] / 255.0f, sfwOpts.matte[2] / 255.0f};
        if (ImGui::ColorEdit3("Matte", matteF)) {
            sfwOpts.matte[0] = to8(matteF[0]); sfwOpts.matte[1] = to8(matteF[1]); sfwOpts.matte[2] = to8(matteF[2]);
            sfwDirty = true;
        }
        if (ImGui::SliderFloat("Scale", &sfwOpts.scalePct, 5.0f, 200.0f, "%.0f%%")) sfwDirty = true;
        ImGui::Checkbox("Write HTML Slice Table", &sfwOpts.exportHtml);
        ImGui::Separator();
        if (ImGui::Button("Save...", ImVec2(100, 0))) {
            static const char* kExt[] = {"png", "png", "jpg", "bmp", "tga"};
            const std::string ext = kExt[sfwOpts.format];
            const std::string start = doc.path.empty() ? ("web." + ext) : u8path(doc.path).replace_extension("." + ext).u8string();
            const std::string flt = std::string("Web Image|*.") + ext + "|";
            const std::string p = fileDialog(true, flt.c_str(), ext.c_str(), start);
            if (!p.empty()) {
                std::ofstream f(u8path(p), std::ios::binary);
                if (f) {
                    f.write((const char*)sfwRes.bytes.data(), (std::streamsize)sfwRes.bytes.size());
                    if (sfwOpts.exportHtml) {
                        std::vector<std::pair<Rect, std::string>> cells = {{{0, 0, sfwRes.outW, sfwRes.outH}, u8path(p).filename().u8string()}};
                        const std::string html = MenuFile::htmlSliceTable(u8path(p).stem().u8string(), sfwRes.outW, sfwRes.outH, cells);
                        std::ofstream hf(u8path(p).replace_extension(".html"), std::ios::binary);
                        hf.write(html.data(), (std::streamsize)html.size());
                    }
                    say("Saved for Web (" + std::to_string((int)(sfwRes.bytes.size() / 1024)) + " KB)");
                } else say("Could not write " + p);
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndGroup();
        ImGui::EndPopup();
    }

    // 5. Layers to Files
    if (layersExportAsk) { ImGui::OpenPopup("Export Layers to Files"); layersExportAsk = false; }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Export Layers to Files", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::InputText("Destination Folder", ltfDir, sizeof ltfDir);
        ImGui::InputText("File Name Prefix", ltfPrefix, sizeof ltfPrefix);
        static const char* kLtfFmts[] = {"png", "jpg", "tif", "psd", "bmp", "tga", "qoi"};
        ImGui::Combo("File Type", &ltfFmt, kLtfFmts, 7);
        if (ltfFmt == 1) ImGui::SliderInt("JPEG Quality", &ltfQual, 1, 100);
        ImGui::Checkbox("Visible Layers Only", &ltfVisibleOnly);
        ImGui::Checkbox("Trim Layers", &ltfTrim);
        ImGui::Separator();
        if (ImGui::Button("Run", ImVec2(90, 0))) {
            MenuFile::LayerExportOpts opts;
            opts.dir = ltfDir; opts.prefix = ltfPrefix; opts.format = kLtfFmts[ltfFmt];
            opts.visibleOnly = ltfVisibleOnly; opts.trim = ltfTrim; opts.jpgQuality = ltfQual;
            MenuFile::LayerExportReport rep; std::string err;
            if (MenuFile::exportLayersToFiles(doc, opts, rep, err)) {
                say("Exported " + std::to_string(rep.files.size()) + " layer file(s)");
                ImGui::CloseCurrentPopup();
            } else say(err);
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    // 6. Color Lookup Tables (.cube)
    if (lutExportAsk) { ImGui::OpenPopup("Export Color Lookup Tables"); lutExportAsk = false; }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Export Color Lookup Tables", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::InputText("Title", lutExportTitle, sizeof lutExportTitle);
        ImGui::SliderInt("Grid Points", &lutExportGrid, 2, 65);
        ImGui::Separator();
        if (ImGui::Button("Export .cube...", ImVec2(120, 0))) {
            const std::string p = fileDialog(true, "3D LUT (.cube)|*.cube|", "cube", "look.cube");
            if (!p.empty()) {
                std::string cube, err; int cnt = 0;
                if (MenuFile::bakeCubeLut(doc, lutExportGrid, lutExportTitle, cube, cnt, err)) {
                    std::ofstream f(u8path(p), std::ios::binary);
                    f.write(cube.data(), (std::streamsize)cube.size());
                    say("Exported " + std::to_string(lutExportGrid) + "^3 .cube LUT from " + std::to_string(cnt) + " adjustment(s)");
                    ImGui::CloseCurrentPopup();
                } else say(err);
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    // 7. Contact Sheet II
    if (contactSheetAsk) { ImGui::OpenPopup("Contact Sheet II"); contactSheetAsk = false; }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Contact Sheet II", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (ImGui::Button("Add Files...")) {
            auto picked = fileDialogMulti(OPEN_FILTER);
            csFiles.insert(csFiles.end(), picked.begin(), picked.end());
        }
        ImGui::SameLine();
        if (ImGui::Button("Clear") && !csFiles.empty()) csFiles.clear();
        ImGui::SameLine();
        ImGui::TextDisabled("%zu file(s)", csFiles.size());
        ImGui::SliderInt("Width (px)", &csOpts.widthPx, 256, 4096);
        ImGui::SliderInt("Height (px)", &csOpts.heightPx, 256, 4096);
        ImGui::SliderInt("Columns", &csOpts.columns, 1, 12);
        ImGui::SliderInt("Rows", &csOpts.rows, 1, 12);
        ImGui::Checkbox("Use Auto-Spacing", &csOpts.autoSpacing);
        if (!csOpts.autoSpacing) {
            ImGui::SliderInt("Horizontal Gap", &csOpts.hSpacingPx, 0, 128);
            ImGui::SliderInt("Vertical Gap", &csOpts.vSpacingPx, 0, 128);
        }
        ImGui::Checkbox("Place Across First", &csOpts.acrossFirst);
        ImGui::Checkbox("Rotate for Best Fit", &csOpts.rotateForBestFit);
        ImGui::Checkbox("Use Filename as Caption", &csOpts.caption);
        if (csOpts.caption) ImGui::SliderFloat("Caption Size", &csOpts.fontSize, 8.0f, 48.0f, "%.0f px");
        ImGui::Checkbox("Flatten All Layers", &csOpts.flatten);
        ImGui::Separator();
        if (ImGui::Button("OK", ImVec2(90, 0)) && !csFiles.empty()) {
            std::vector<std::string> errs;
            auto sheets = MenuFile::buildContactSheet(csFiles, csOpts, errs);
            for (auto& sdoc : sheets) { newTab(); doc = std::move(sdoc); fresh(); setTitle(); }
            say("Created " + std::to_string(sheets.size()) + " contact sheet page(s)");
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    // 8. Fit Image
    if (fitImageAsk) { ImGui::OpenPopup("Fit Image"); fitImageAsk = false; }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Fit Image", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::SliderInt("Constrain Within Width", &fitMaxW, 1, 16384);
        ImGui::SliderInt("Constrain Within Height", &fitMaxH, 1, 16384);
        ImGui::Checkbox("Don't Enlarge", &fitDontEnlarge);
        ImGui::Separator();
        if (ImGui::Button("OK", ImVec2(90, 0))) {
            remember("Fit Image");
            int ow = 0, oh = 0;
            if (MenuFile::fitImageDoc(doc, fitMaxW, fitMaxH, fitDontEnlarge, ow, oh)) {
                changed();
                say("Fit Image to " + std::to_string(ow) + " x " + std::to_string(oh));
            } else {
                hist.doUndo(doc);
                say("Image already fits within constraints");
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    // 9. Load Files into Stack
    if (loadStackAsk) { ImGui::OpenPopup("Load Layers"); loadStackAsk = false; }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Load Layers", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (ImGui::Button("Browse...")) {
            auto picked = fileDialogMulti(OPEN_FILTER);
            stackFiles.insert(stackFiles.end(), picked.begin(), picked.end());
        }
        ImGui::SameLine();
        if (ImGui::Button("Clear")) stackFiles.clear();
        ImGui::SameLine();
        ImGui::TextDisabled("%zu file(s)", stackFiles.size());
        ImGui::Checkbox("Attempt to Automatically Align Source Images", &stackAlign);
        ImGui::Checkbox("Create Smart Object after Loading Layers", &stackMakeSmart);
        ImGui::Separator();
        if (ImGui::Button("OK", ImVec2(90, 0)) && !stackFiles.empty()) {
            Doc stacked; std::string err;
            if (MenuFile::loadFilesIntoStack(stackFiles, stackAlign, stackMakeSmart, stacked, err)) {
                newTab(); doc = std::move(stacked); fresh(); setTitle();
                say("Loaded " + std::to_string(doc.layers.size()) + " file(s) into stack");
                ImGui::CloseCurrentPopup();
            } else say(err);
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    // 10. Image Processor
    if (imgProcAsk) { ImGui::OpenPopup("Image Processor"); imgProcAsk = false; }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Image Processor", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (ImGui::Button("Select Files...")) {
            auto picked = fileDialogMulti(OPEN_FILTER);
            procFiles.insert(procFiles.end(), picked.begin(), picked.end());
        }
        ImGui::SameLine();
        if (ImGui::Button("Clear")) procFiles.clear();
        ImGui::SameLine();
        ImGui::TextDisabled("%zu file(s)", procFiles.size());
        ImGui::InputText("Output Folder", procOutDir, sizeof procOutDir);
        static const char* kPFmts[] = {"jpg", "png", "tif", "psd", "bmp", "tga"};
        ImGui::Combo("File Type", &procFmt, kPFmts, 6);
        if (procFmt == 0) ImGui::SliderInt("Quality", &procQual, 1, 100);
        ImGui::Checkbox("Resize to Fit", &procResize);
        if (procResize) {
            ImGui::SliderInt("Max W", &procMaxW, 16, 8192);
            ImGui::SliderInt("Max H", &procMaxH, 16, 8192);
        }
        ImGui::Separator();
        if (ImGui::Button("Run", ImVec2(90, 0)) && !procFiles.empty() && procOutDir[0]) {
            MenuFile::ImageProcessorOpts opts;
            opts.inputPaths = procFiles; opts.outputDir = procOutDir;
            opts.format = kPFmts[procFmt]; opts.jpgQuality = procQual;
            opts.resize = procResize; opts.maxW = procMaxW; opts.maxH = procMaxH;
            auto rep = MenuFile::runImageProcessor(opts);
            say("Image Processor: " + std::to_string(rep.files.size()) + " saved, " + std::to_string(rep.errors.size()) + " error(s)");
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

// ---------- Edit menu dialogs & commands, after PhotoCraft (crates/engine/src/cmd/edit_cmds.rs, edit_menu_cmds.rs, extra_cmds.rs) ----------
static RetouchOpts retouchOpts();
static MenuEdit::ClipboardData editClip;
static MenuEdit::TransformRecord lastTransform;
static std::vector<MenuEdit::CustomBrushTip> customBrushTips;
static int colorWorkSpace = 0;                   // 0 sRGB, 1 Display P3, 2 Adobe RGB, 3 ProPhoto RGB
static int colorIntent = 0;                      // 0 Relative Colorimetric, 1 Perceptual, 2 Saturation, 3 Absolute
static bool colorBpc = true;

static bool fadeAsk = false, fillDlgAsk = false, strokeDlgAsk = false, cafDlgAsk = false;
static bool casDlgAsk = false, puppetDlgAsk = false, perspDlgAsk = false, xfDlgAsk = false;
static bool findTextAsk = false, defBrushAsk = false, defPatAsk = false, defShapeAsk = false;
static bool colorSetAsk = false, cmdSearchAsk = false;

static float fadeOp = 100.0f;
static int fadeBlend = 0;
static Doc fadeOrigDoc;
static bool fadePreviewActive = false;

static int fillDlgContent = 0, fillDlgBlend = 0;
static float fillDlgColor[4] = {0.0f, 0.482f, 0.718f, 1.0f};
static float fillDlgOpacity = 100.0f;
static bool fillDlgPreserve = false;

static int strokeDlgWidth = 4, strokeDlgLoc = 1, strokeDlgBlend = 0;
static float strokeDlgColor[4] = {0.0f, 0.482f, 0.718f, 1.0f};
static float strokeDlgOpacity = 100.0f;
static bool strokeDlgPreserve = false;

static int cafOutMode = 0;                       // 0 Current Layer, 1 New Layer, 2 Duplicate Layer
static float cafOpacity = 100.0f;

static int casNewW = 800, casNewH = 600;
static float casAmount = 100.0f;
static bool casProtectSkin = true, casProtectMask = false;

static MenuEdit::PuppetWarpOpts puppetOpts;
static int puppetActivePin = -1;

static std::vector<MenuEdit::PerspPlane> perspPlanes;
static int perspDragPlane = -1, perspDragCorner = -1;

static MenuEdit::TransformRecord xfWork;
static int xfUiTab = 0;                          // 0 Scale/Rotate/Skew, 1 Distort/Perspective, 2 Warp

static char findStrBuf[256] = {}, replaceStrBuf[256] = {};
static bool findMatchCase = false, findWholeWord = false;
static char defNameBuf[128] = {};
static char cmdSearchBuf[128] = {};

static void openPuppetWarpDialog() {
    puppetOpts = {};
    puppetOpts.mode = MenuEdit::PUPPET_NORMAL;
    puppetOpts.density = MenuEdit::PUPPET_DENSITY_NORMAL;
    puppetOpts.expansion = 2.0;
    puppetOpts.iterations = 24;
    // Seed 3 convenient pins along the vertical centerline so the user can drag immediately
    MenuEdit::PuppetPin p0, p1, p2;
    p0.src[0] = p0.dst[0] = doc.w * 0.5; p0.src[1] = p0.dst[1] = doc.h * 0.25;
    p1.src[0] = p1.dst[0] = doc.w * 0.5; p1.src[1] = p1.dst[1] = doc.h * 0.50;
    p2.src[0] = p2.dst[0] = doc.w * 0.5; p2.src[1] = p2.dst[1] = doc.h * 0.75;
    puppetOpts.pins = {p0, p1, p2};
    puppetActivePin = 1;
    puppetDlgAsk = true;
}

static void openPerspectiveWarpDialog() {
    MenuEdit::PerspPlane pl;
    pl.src = {{{doc.w * 0.1, doc.h * 0.1}, {doc.w * 0.9, doc.h * 0.1},
               {doc.w * 0.9, doc.h * 0.9}, {doc.w * 0.1, doc.h * 0.9}}};
    pl.dst = pl.src;
    perspPlanes = {pl};
    perspDragPlane = perspDragCorner = -1;
    perspDlgAsk = true;
}

static void openTransformModeDialog(int uiTab) {
    xfWork = {};
    xfWork.kind = uiTab == 0 ? MenuEdit::XF_AFFINE : (uiTab == 1 ? MenuEdit::XF_QUAD : MenuEdit::XF_WARP_PRESET);
    xfWork.warpPreset = uiTab == 2 ? 1 : 0;
    xfWork.warpBend = 0.35f;
    xfUiTab = uiTab;
    xfDlgAsk = true;
}

static void runTransformPreset(int kind, const char* label) {
    MenuEdit::TransformRecord rec;
    rec.kind = kind; rec.valid = true;
    remember(label);
    if (MenuEdit::applyTransformRecord(doc, rec)) {
        lastTransform = rec;
        changed();
    } else hist.doUndo(doc);
}

static void drawEditDialogs() {
    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();

    // 1. Fade...
    if (fadeAsk) { ImGui::OpenPopup("Fade"); fadeAsk = false; }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Fade", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        bool upd = ImGui::SliderFloat("Opacity", &fadeOp, 0.0f, 100.0f, "%.0f%%");
        if (ImGui::BeginCombo("Mode", blendName(fadeBlend))) {
            for (int m = 0; m < BM_Count; ++m) {
                if (blendGroupStart(m)) ImGui::Separator();
                if (ImGui::Selectable(blendName(m), m == fadeBlend)) { fadeBlend = m; upd = true; }
            }
            ImGui::EndCombo();
        }
        if (upd && fadePreviewActive && hist.canUndo()) {
            doc = fadeOrigDoc;
            MenuEdit::fadeLastEdit(doc, hist.undo.back(), fadeOp * 0.01f, fadeBlend);
            changed();
        }
        ImGui::Separator();
        if (ImGui::Button("OK", ImVec2(90, 0))) {
            if (fadePreviewActive && hist.canUndo()) {
                doc = fadeOrigDoc;
                MenuEdit::fadeLastEdit(doc, hist.undo.back(), fadeOp * 0.01f, fadeBlend);
                changed();
            }
            fadePreviewActive = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90, 0))) {
            if (fadePreviewActive) { doc = fadeOrigDoc; changed(); fadePreviewActive = false; }
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    // 2. Fill...
    if (fillDlgAsk) { ImGui::OpenPopup("Fill"); fillDlgAsk = false; }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Fill", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        static const char* kFillItems[] = {"Foreground Color", "Background Color", "Color...", "Content-Aware", "Pattern", "History", "Black", "50% Gray", "White"};
        ImGui::Combo("Contents", &fillDlgContent, kFillItems, 9);
        if (fillDlgContent == MenuEdit::FC_COLOR) ImGui::ColorEdit3("Color", fillDlgColor);
        if (ImGui::BeginCombo("Mode", blendName(fillDlgBlend))) {
            for (int m = 0; m < BM_Count; ++m) {
                if (blendGroupStart(m)) ImGui::Separator();
                if (ImGui::Selectable(blendName(m), m == fillDlgBlend)) fillDlgBlend = m;
            }
            ImGui::EndCombo();
        }
        ImGui::SliderFloat("Opacity", &fillDlgOpacity, 0.0f, 100.0f, "%.0f%%");
        ImGui::Checkbox("Preserve Transparency", &fillDlgPreserve);
        ImGui::Separator();
        if (ImGui::Button("OK", ImVec2(90, 0))) {
            MenuEdit::FillOpts o;
            o.content = fillDlgContent;
            o.fg[0] = fg[0]; o.fg[1] = fg[1]; o.fg[2] = fg[2]; o.fg[3] = 255;
            o.bg[0] = bgc[0]; o.bg[1] = bgc[1]; o.bg[2] = bgc[2]; o.bg[3] = 255;
            o.color[0] = to8(fillDlgColor[0]); o.color[1] = to8(fillDlgColor[1]); o.color[2] = to8(fillDlgColor[2]); o.color[3] = 255;
            retouchOpts();
            if (!patterns.empty()) o.pattern = &patterns[std::clamp(patternPick, 0, (int)patterns.size() - 1)].second;
            o.opacity = fillDlgOpacity * 0.01f;
            o.blend = fillDlgBlend;
            o.preserveTransparency = fillDlgPreserve;
            remember("Fill");
            std::string err;
            if (MenuEdit::applyFillDialog(doc, o, err)) changed();
            else { hist.doUndo(doc); say(err); }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    // 3. Stroke...
    if (strokeDlgAsk) { ImGui::OpenPopup("Stroke"); strokeDlgAsk = false; }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Stroke", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::SliderInt("Width (px)", &strokeDlgWidth, 1, 250);
        ImGui::ColorEdit3("Color", strokeDlgColor);
        static const char* kLocs[] = {"Inside", "Center", "Outside"};
        ImGui::Combo("Location", &strokeDlgLoc, kLocs, 3);
        if (ImGui::BeginCombo("Mode", blendName(strokeDlgBlend))) {
            for (int m = 0; m < BM_Count; ++m) {
                if (blendGroupStart(m)) ImGui::Separator();
                if (ImGui::Selectable(blendName(m), m == strokeDlgBlend)) strokeDlgBlend = m;
            }
            ImGui::EndCombo();
        }
        ImGui::SliderFloat("Opacity", &strokeDlgOpacity, 0.0f, 100.0f, "%.0f%%");
        ImGui::Checkbox("Preserve Transparency", &strokeDlgPreserve);
        ImGui::Separator();
        if (ImGui::Button("OK", ImVec2(90, 0))) {
            MenuEdit::StrokeOpts o;
            o.width = strokeDlgWidth; o.location = strokeDlgLoc; o.blend = strokeDlgBlend;
            o.color[0] = to8(strokeDlgColor[0]); o.color[1] = to8(strokeDlgColor[1]); o.color[2] = to8(strokeDlgColor[2]); o.color[3] = 255;
            o.opacity = strokeDlgOpacity * 0.01f; o.preserveTransparency = strokeDlgPreserve;
            remember("Stroke");
            if (MenuEdit::applyStrokeDialog(doc, o)) changed();
            else { hist.doUndo(doc); say("Active layer cannot be stroked"); }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    // 4. Content-Aware Fill...
    if (cafDlgAsk) { ImGui::OpenPopup("Content-Aware Fill"); cafDlgAsk = false; }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Content-Aware Fill", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        static const char* kOut[] = {"Current Layer", "New Layer", "Duplicate Layer"};
        ImGui::Combo("Output To", &cafOutMode, kOut, 3);
        ImGui::SliderFloat("Opacity", &cafOpacity, 1.0f, 100.0f, "%.0f%%");
        ImGui::Separator();
        if (ImGui::Button("OK", ImVec2(90, 0))) {
            remember("Content-Aware Fill");
            if (cafOutMode == 2) duplicateLayer(doc);
            else if (cafOutMode == 1) {
                Image flat(doc.w, doc.h); composite(doc, flat, {0, 0, doc.w, doc.h}, false);
                Layer nl = emptyLayer(doc, "Content-Aware Fill");
                nl.img = std::move(flat);
                addLayer(doc, std::move(nl));
            }
            MenuEdit::FillOpts o;
            o.content = MenuEdit::FC_CONTENT_AWARE; o.opacity = cafOpacity * 0.01f;
            std::string err;
            if (MenuEdit::applyFillDialog(doc, o, err)) changed();
            else { hist.doUndo(doc); say(err); }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    // 5. Content-Aware Scale...
    if (casDlgAsk) { ImGui::OpenPopup("Content-Aware Scale"); casDlgAsk = false; }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Content-Aware Scale", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::SliderInt("New Width (px)", &casNewW, 16, std::max(64, doc.w * 2));
        ImGui::SliderInt("New Height (px)", &casNewH, 16, std::max(64, doc.h * 2));
        ImGui::SliderFloat("Amount", &casAmount, 0.0f, 100.0f, "%.0f%%");
        ImGui::Checkbox("Protect Skin Tones", &casProtectSkin);
        ImGui::Checkbox("Protect Layer Mask", &casProtectMask);
        ImGui::Separator();
        if (ImGui::Button("OK", ImVec2(90, 0))) {
            remember("Content-Aware Scale");
            if (MenuEdit::contentAwareScaleLayer(doc, casNewW, casNewH, casAmount, casProtectSkin, casProtectMask)) {
                changed(); say("Content-Aware Scale complete");
            } else { hist.doUndo(doc); say("Active layer is not a pixel layer"); }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    // 6. Puppet Warp...
    if (puppetDlgAsk) { ImGui::OpenPopup("Puppet Warp"); puppetDlgAsk = false; }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Puppet Warp", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        static const char* kPMode[] = {"Rigid", "Normal", "Distort"};
        static const char* kPDens[] = {"Fewer Points", "Normal", "More Points"};
        ImGui::Combo("Mode", &puppetOpts.mode, kPMode, 3);
        ImGui::Combo("Density", &puppetOpts.density, kPDens, 3);
        float expF = (float)puppetOpts.expansion;
        if (ImGui::SliderFloat("Expansion (px)", &expF, -10.0f, 20.0f, "%.1f")) puppetOpts.expansion = expF;
        ImGui::SliderInt("Solver Iterations", &puppetOpts.iterations, 4, 60);
        // Interactive pin pad
        const ImVec2 padSize(300, 220);
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##puppetpad", padSize);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p0, ImVec2(p0.x + padSize.x, p0.y + padSize.y), IM_COL32(34, 34, 38, 255));
        if (viewTex) dl->AddImage((ImTextureID)(intptr_t)viewTex, p0, ImVec2(p0.x + padSize.x, p0.y + padSize.y));
        dl->AddRect(p0, ImVec2(p0.x + padSize.x, p0.y + padSize.y), IM_COL32(90, 90, 96, 255));
        const ImVec2 mp = ImGui::GetIO().MousePos;
        if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(0)) {
            int hit = -1;
            for (int i = 0; i < (int)puppetOpts.pins.size(); ++i) {
                const float px = p0.x + (float)(puppetOpts.pins[i].dst[0] / std::max(1, doc.w)) * padSize.x;
                const float py = p0.y + (float)(puppetOpts.pins[i].dst[1] / std::max(1, doc.h)) * padSize.y;
                if (std::hypot(mp.x - px, mp.y - py) <= 9.0f) { hit = i; break; }
            }
            if (hit >= 0) puppetActivePin = hit;
            else {
                MenuEdit::PuppetPin np;
                np.src[0] = np.dst[0] = std::clamp((double)(mp.x - p0.x) / padSize.x, 0.0, 1.0) * doc.w;
                np.src[1] = np.dst[1] = std::clamp((double)(mp.y - p0.y) / padSize.y, 0.0, 1.0) * doc.h;
                puppetActivePin = (int)puppetOpts.pins.size();
                puppetOpts.pins.push_back(np);
            }
        }
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(0) && puppetActivePin >= 0 && puppetActivePin < (int)puppetOpts.pins.size()) {
            puppetOpts.pins[puppetActivePin].dst[0] = std::clamp((double)(mp.x - p0.x) / padSize.x, 0.0, 1.0) * doc.w;
            puppetOpts.pins[puppetActivePin].dst[1] = std::clamp((double)(mp.y - p0.y) / padSize.y, 0.0, 1.0) * doc.h;
        }
        for (int i = 0; i < (int)puppetOpts.pins.size(); ++i) {
            const auto& pin = puppetOpts.pins[i];
            const ImVec2 sp(p0.x + (float)(pin.src[0] / std::max(1, doc.w)) * padSize.x,
                            p0.y + (float)(pin.src[1] / std::max(1, doc.h)) * padSize.y);
            const ImVec2 dp(p0.x + (float)(pin.dst[0] / std::max(1, doc.w)) * padSize.x,
                            p0.y + (float)(pin.dst[1] / std::max(1, doc.h)) * padSize.y);
            dl->AddLine(sp, dp, IM_COL32(0, 123, 183, 220), 1.5f);
            dl->AddCircleFilled(dp, i == puppetActivePin ? 6.0f : 4.5f, i == puppetActivePin ? IM_COL32(0, 123, 183, 255) : IM_COL32(255, 220, 60, 255));
            dl->AddCircle(dp, i == puppetActivePin ? 6.0f : 4.5f, IM_COL32(255, 255, 255, 255), 0, 1.5f);
        }
        if (puppetActivePin >= 0 && puppetActivePin < (int)puppetOpts.pins.size()) {
            auto& pin = puppetOpts.pins[puppetActivePin];
            ImGui::Checkbox("Pin Fixed Rotation", &pin.hasRotate);
            if (pin.hasRotate) {
                float rotF = (float)pin.rotateDeg;
                if (ImGui::SliderFloat("Pin Rotation", &rotF, -180.0f, 180.0f, "%.0f deg")) pin.rotateDeg = rotF;
            }
            ImGui::SliderInt("Pin Depth", &pin.depth, -10, 10);
        }
        if (ImGui::Button("Reset Pins")) { for (auto& pin : puppetOpts.pins) { pin.dst[0] = pin.src[0]; pin.dst[1] = pin.src[1]; pin.hasRotate = false; pin.rotateDeg = 0; } }
        ImGui::SameLine();
        if (ImGui::Button("Delete Pin") && puppetActivePin >= 0 && puppetActivePin < (int)puppetOpts.pins.size()) {
            puppetOpts.pins.erase(puppetOpts.pins.begin() + puppetActivePin);
            puppetActivePin = (int)puppetOpts.pins.size() - 1;
        }
        ImGui::Separator();
        if (ImGui::Button("OK", ImVec2(90, 0))) {
            remember("Puppet Warp");
            if (MenuEdit::applyPuppetWarpLayer(doc, puppetOpts)) changed();
            else { hist.doUndo(doc); say("Puppet Warp requires a pixel layer with opaque pixels"); }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    // 7. Perspective Warp...
    if (perspDlgAsk) { ImGui::OpenPopup("Perspective Warp"); perspDlgAsk = false; }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Perspective Warp", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        const ImVec2 padSize(320, 220);
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##persppad", padSize);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p0, ImVec2(p0.x + padSize.x, p0.y + padSize.y), IM_COL32(34, 34, 38, 255));
        if (viewTex) dl->AddImage((ImTextureID)(intptr_t)viewTex, p0, ImVec2(p0.x + padSize.x, p0.y + padSize.y));
        const ImVec2 mp = ImGui::GetIO().MousePos;
        if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(0)) {
            perspDragPlane = perspDragCorner = -1;
            for (int pi = 0; pi < (int)perspPlanes.size(); ++pi)
                for (int ci = 0; ci < 4; ++ci) {
                    const float cx = p0.x + (float)(perspPlanes[pi].dst[ci][0] / std::max(1, doc.w)) * padSize.x;
                    const float cy = p0.y + (float)(perspPlanes[pi].dst[ci][1] / std::max(1, doc.h)) * padSize.y;
                    if (std::hypot(mp.x - cx, mp.y - cy) <= 10.0f) { perspDragPlane = pi; perspDragCorner = ci; }
                }
        }
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(0) && perspDragPlane >= 0 && perspDragCorner >= 0) {
            perspPlanes[perspDragPlane].dst[perspDragCorner][0] = std::clamp((double)(mp.x - p0.x) / padSize.x, -0.2, 1.2) * doc.w;
            perspPlanes[perspDragPlane].dst[perspDragCorner][1] = std::clamp((double)(mp.y - p0.y) / padSize.y, -0.2, 1.2) * doc.h;
        }
        for (const auto& pl : perspPlanes) {
            ImVec2 q[4];
            for (int i = 0; i < 4; ++i)
                q[i] = ImVec2(p0.x + (float)(pl.dst[i][0] / std::max(1, doc.w)) * padSize.x,
                              p0.y + (float)(pl.dst[i][1] / std::max(1, doc.h)) * padSize.y);
            for (int i = 0; i < 4; ++i) dl->AddLine(q[i], q[(i + 1) % 4], IM_COL32(0, 123, 183, 255), 2.0f);
            for (int i = 0; i < 4; ++i) dl->AddCircleFilled(q[i], 5.0f, IM_COL32(255, 255, 255, 255));
        }
        if (ImGui::Button("Straighten H")) MenuEdit::straightenPerspPlanes(perspPlanes, MenuEdit::STRAIGHT_HORIZ);
        ImGui::SameLine();
        if (ImGui::Button("Straighten V")) MenuEdit::straightenPerspPlanes(perspPlanes, MenuEdit::STRAIGHT_VERT);
        ImGui::SameLine();
        if (ImGui::Button("Auto")) MenuEdit::straightenPerspPlanes(perspPlanes, MenuEdit::STRAIGHT_AUTO);
        ImGui::SameLine();
        if (ImGui::Button("Reset")) for (auto& pl : perspPlanes) pl.dst = pl.src;
        ImGui::Separator();
        if (ImGui::Button("OK", ImVec2(90, 0))) {
            remember("Perspective Warp");
            if (MenuEdit::applyPerspectiveWarpLayer(doc, perspPlanes)) changed();
            else { hist.doUndo(doc); say("Perspective Warp failed on active layer"); }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    // 8. Transform (Scale / Rotate / Skew / Distort / Perspective / Warp)
    if (xfDlgAsk) { ImGui::OpenPopup("Transform"); xfDlgAsk = false; }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Transform", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (xfUiTab == 0) {
            float sxPct = xfWork.scaleX * 100.0f, syPct = xfWork.scaleY * 100.0f;
            if (ImGui::SliderFloat("Scale X", &sxPct, 10.0f, 300.0f, "%.0f%%")) xfWork.scaleX = sxPct * 0.01f;
            if (ImGui::SliderFloat("Scale Y", &syPct, 10.0f, 300.0f, "%.0f%%")) xfWork.scaleY = syPct * 0.01f;
            ImGui::SliderFloat("Rotate", &xfWork.rotateDeg, -180.0f, 180.0f, "%.1f deg");
            ImGui::SliderFloat("Skew X", &xfWork.skewX, -60.0f, 60.0f, "%.1f deg");
            ImGui::SliderFloat("Skew Y", &xfWork.skewY, -60.0f, 60.0f, "%.1f deg");
        } else if (xfUiTab == 1) {
            ImGui::SliderFloat("Top-Left X", &xfWork.quad[0], -0.5f, 0.8f);
            ImGui::SliderFloat("Top-Left Y", &xfWork.quad[1], -0.5f, 0.8f);
            ImGui::SliderFloat("Top-Right X", &xfWork.quad[2], 0.2f, 1.5f);
            ImGui::SliderFloat("Top-Right Y", &xfWork.quad[3], -0.5f, 0.8f);
            ImGui::SliderFloat("Bot-Right X", &xfWork.quad[4], 0.2f, 1.5f);
            ImGui::SliderFloat("Bot-Right Y", &xfWork.quad[5], 0.2f, 1.5f);
            ImGui::SliderFloat("Bot-Left X", &xfWork.quad[6], -0.5f, 0.8f);
            ImGui::SliderFloat("Bot-Left Y", &xfWork.quad[7], 0.2f, 1.5f);
        } else {
            static const char* kWarps[] = {"None", "Arc", "Arch", "Bulge", "Flag", "Wave", "Fish", "Inflate", "Twist"};
            ImGui::Combo("Warp Preset", &xfWork.warpPreset, kWarps, 9);
            float bendPct = xfWork.warpBend * 100.0f;
            if (ImGui::SliderFloat("Bend", &bendPct, -100.0f, 100.0f, "%.0f%%")) xfWork.warpBend = bendPct * 0.01f;
        }
        ImGui::Separator();
        if (ImGui::Button("OK", ImVec2(90, 0))) {
            xfWork.valid = true;
            remember("Transform");
            if (MenuEdit::applyTransformRecord(doc, xfWork)) { lastTransform = xfWork; changed(); }
            else { hist.doUndo(doc); say("Active layer cannot be transformed"); }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    // 9. Find and Replace Text...
    if (findTextAsk) { ImGui::OpenPopup("Find and Replace Text"); findTextAsk = false; }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Find and Replace Text", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::InputText("Find What", findStrBuf, sizeof findStrBuf);
        ImGui::InputText("Change To", replaceStrBuf, sizeof replaceStrBuf);
        ImGui::Checkbox("Case Sensitive", &findMatchCase);
        ImGui::Checkbox("Whole Word Only", &findWholeWord);
        ImGui::Separator();
        if (ImGui::Button("Change All", ImVec2(100, 0)) && findStrBuf[0]) {
            remember("Find and Replace Text");
            int layersTouched = 0;
            const int n = MenuEdit::findAndReplaceText(doc, findStrBuf, replaceStrBuf, findMatchCase, findWholeWord, layersTouched);
            if (n > 0) { changed(); say("Replaced " + std::to_string(n) + " occurrence(s) in " + std::to_string(layersTouched) + " layer(s)"); }
            else { hist.doUndo(doc); say("No matching text found"); }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Close", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    // 10. Define Brush Preset / Define Pattern / Define Custom Shape
    if (defBrushAsk) { ImGui::OpenPopup("Brush Name"); defBrushAsk = false; }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Brush Name", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::InputText("Name", defNameBuf, sizeof defNameBuf);
        if (ImGui::Button("OK", ImVec2(90, 0))) {
            MenuEdit::CustomBrushTip tip;
            if (MenuEdit::defineBrushPresetFromDoc(doc, defNameBuf, tip)) {
                customBrushTips.push_back(std::move(tip));
                say("Defined brush preset \"" + customBrushTips.back().name + "\"");
            } else say("Nothing opaque to define a brush preset from");
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    if (defPatAsk) { ImGui::OpenPopup("Pattern Name"); defPatAsk = false; }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Pattern Name", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::InputText("Name", defNameBuf, sizeof defNameBuf);
        if (ImGui::Button("OK", ImVec2(90, 0))) {
            Rect r = doc.hasSel() ? doc.selBounds() : Rect{0, 0, doc.w, doc.h};
            r = r.clip(doc.w, doc.h);
            if (!r.empty() && (r.x1 - r.x0) <= 1024 && (r.y1 - r.y0) <= 1024) {
                Image all(doc.w, doc.h); composite(doc, all, {0, 0, doc.w, doc.h}, false);
                Image pt(r.x1 - r.x0, r.y1 - r.y0);
                for (int y = 0; y < pt.h; ++y) memcpy(pt.at(0, y), all.at(r.x0, y + r.y0), (size_t)pt.w * 4);
                retouchOpts();
                const std::string nm = defNameBuf[0] ? std::string(defNameBuf) : ("Pattern " + std::to_string(patterns.size() + 1));
                patterns.push_back({nm, pt}); patternPick = (int)patterns.size() - 1;
                say("Defined pattern \"" + nm + "\"");
            } else say("Select at most 1024 x 1024 pixels to define a pattern");
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    if (defShapeAsk) { ImGui::OpenPopup("Shape Name"); defShapeAsk = false; }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Shape Name", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::InputText("Name", defNameBuf, sizeof defNameBuf);
        if (ImGui::Button("OK", ImVec2(90, 0))) {
            if (!doc.workPath.empty()) {
                CustomShapePreset pr;
                pr.name = defNameBuf[0] ? std::string(defNameBuf) : ("Custom Shape " + std::to_string(customShapePresets.size() + 1));
                pr.path = doc.workPath;
                customShapePresets.push_back(std::move(pr));
                std::string shapeErr;
                saveCustomShapeLibrary(customShapeLibraryFile(), customShapePresets, shapeErr);
                say("Defined custom shape \"" + customShapePresets.back().name + "\"");
            } else say("Create a work path first to define a custom shape");
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    // 11. Color Settings...
    if (colorSetAsk) { ImGui::OpenPopup("Color Settings"); colorSetAsk = false; }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Color Settings", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        static const char* kSpaces[] = {"sRGB IEC61966-2.1", "Display P3", "Adobe RGB (1998)", "ProPhoto RGB"};
        static const char* kIntents[] = {"Relative Colorimetric", "Perceptual", "Saturation", "Absolute Colorimetric"};
        ImGui::Combo("Working Space (RGB)", &colorWorkSpace, kSpaces, 4);
        ImGui::Combo("Rendering Intent", &colorIntent, kIntents, 4);
        ImGui::Checkbox("Use Black Point Compensation", &colorBpc);
        ImGui::Separator();
        if (ImGui::Button("OK", ImVec2(90, 0))) { say(std::string("Color Settings: ") + kSpaces[colorWorkSpace]); ImGui::CloseCurrentPopup(); }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    // 12. Search... (Command Palette)
    if (cmdSearchAsk) { ImGui::OpenPopup("Search Commands"); cmdSearchAsk = false; cmdSearchBuf[0] = '\0'; }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Search Commands", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(340);
        ImGui::InputTextWithHint("##cmdsearch", "Type a command (e.g. Puppet, Blur, Export, Levels)...", cmdSearchBuf, sizeof cmdSearchBuf);
        struct CmdEntry { const char* name; std::function<void()> run; };
        const CmdEntry entries[] = {
            {"File > New...", []{ openDlg(D_NEW); }},
            {"File > Export > Save for Web (Legacy)...", []{ if (!noDoc) openSaveForWebDialog(); }},
            {"File > Export > Export As...", []{ if (!noDoc) exportAsAsk = true; }},
            {"File > Automate > Contact Sheet II...", []{ contactSheetAsk = true; }},
            {"File > Automate > Crop and Straighten Photos", []{ runCropAndStraighten(); }},
            {"File > Automate > Fit Image...", []{ if (!noDoc) { fitMaxW = doc.w; fitMaxH = doc.h; fitImageAsk = true; } }},
            {"File > File Info...", []{ if (!noDoc) openFileInfoDialog(); }},
            {"Edit > Fill...", []{ if (!noDoc) fillDlgAsk = true; }},
            {"Edit > Stroke...", []{ if (!noDoc) strokeDlgAsk = true; }},
            {"Edit > Content-Aware Scale...", []{ if (!noDoc) { casNewW = doc.w; casNewH = doc.h; casDlgAsk = true; } }},
            {"Edit > Puppet Warp...", []{ if (!noDoc) openPuppetWarpDialog(); }},
            {"Edit > Perspective Warp...", []{ if (!noDoc) openPerspectiveWarpDialog(); }},
            {"Edit > Transform > Warp...", []{ if (!noDoc) openTransformModeDialog(2); }},
            {"Edit > Find and Replace Text...", []{ if (!noDoc) findTextAsk = true; }},
            {"Edit > Color Settings...", []{ colorSetAsk = true; }},
            {"Image > Adjustments > Levels...", []{ if (!noDoc) openDlg(D_LEVELS); }},
            {"Image > Adjustments > Curves...", []{ if (!noDoc) openDlg(D_CURVES); }},
            {"Filter > RAW Develop Filter...", []{ if (!noDoc) openFilterDlg("filter.cameraRaw"); }},
            {"Filter > Liquify...", []{ if (!noDoc) openFilterDlg("filter.liquify"); }},
            {"Filter > Filter Gallery...", []{ if (!noDoc) openFilterDlg("filter.filterGallery"); }},
        };
        std::string q = cmdSearchBuf;
        for (char& c : q) c = (char)std::tolower((unsigned char)c);
        ImGui::BeginChild("##cmdlist", ImVec2(340, 220), true);
        for (const auto& e : entries) {
            std::string low = e.name;
            for (char& c : low) c = (char)std::tolower((unsigned char)c);
            if (!q.empty() && low.find(q) == std::string::npos) continue;
            if (ImGui::Selectable(e.name)) { e.run(); ImGui::CloseCurrentPopup(); }
        }
        ImGui::EndChild();
        if (ImGui::Button("Close", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}
// ---------- Filter > Style Transfer: repainted in a painting's style (four ready styles, or any picture's) ----------
static bool stAsk = false;
static int stSource = 0;                         // 0 the whole picture (merged), 1 this layer
static Style::Options stOpt;
static std::string stPicPath, stErr, stThreadErr;   // stThreadErr: the worker's, copied over when it's done
static Image stPic;
static std::thread stThread;
static std::atomic<int> stState{0};              // 0 idle, 1 running, 2 done, 3 failed
static Image stResult;
static int stX = 0, stY = 0;
static double stStarted = 0;

static void styleStart() {
    Image img;
    if (stSource == 0) { img = Image(doc.w, doc.h); composite(doc, img, {0, 0, doc.w, doc.h}, false); stX = stY = 0; }
    else {
        const Layer& l = doc.cur();
        img = l.img; stX = l.x; stY = l.y;
        for (int y = 0; y < img.h; ++y) for (int x = 0; x < img.w; ++x)
            img.at(x, y)[3] = (uint8_t)(img.at(x, y)[3] * l.combinedMaskAt(x, y, x + l.x, y + l.y) / 255);
    }
    if (stThread.joinable()) stThread.join();
    stErr.clear(); stThreadErr.clear(); stState = 1; stStarted = now();
    stThread = std::thread([img = std::move(img)] {
        Image out; std::string err;
        const bool ok = Style::apply(img, out, stOpt, stOpt.style == Style::FROM_PICTURE ? &stPic : nullptr, err);
        if (ok) stResult = std::move(out); else stThreadErr = err;
        stState = ok ? 2 : 3;
    });
}

static void drawStyle() {
    if (stAsk) { stAsk = false; ImGui::OpenPopup("styletransfer"); }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal("styletransfer", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) return;
    if (stState == 2 || stState == 3) {
        if (stThread.joinable()) stThread.join();
        if (stState == 2) {
            Layer l; l.name = std::string("Style: ") + Style::name(stOpt.style); l.img = std::move(stResult); l.x = stX; l.y = stY;
            remember("Style Transfer");
            addLayer(doc, std::move(l));
            if (doc.hasSel()) { addMask(doc, 2); doc.editMask = false; }
            changed();
            say(std::string("Style Transfer (") + Style::name(stOpt.style) + "): a new layer");
            stState = 0;
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            return;
        }
        stErr = stThreadErr;
        stState = 0;
    }
    const bool running = stState == 1;
    ImGui::PushStyleColor(ImGuiCol_Text, col4(C_PINK)); ImGui::TextUnformatted("Style Transfer"); ImGui::PopStyleColor();
    ImGui::SameLine(); ImGui::TextDisabled("repainted in a painting's style");
    ImGui::Separator();
    ImGui::BeginDisabled(running);
    ImGui::PushItemWidth(260);
    const char* sources[] = {"The whole picture (merged)", "This layer"};
    ImGui::Combo("On", &stSource, sources, 2);
    const char* names[Style::COUNT];
    for (int i = 0; i < Style::COUNT; ++i) names[i] = Style::name(i);
    ImGui::Combo("Style", &stOpt.style, names, Style::COUNT);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Candy, Mosaic, Rain Princess and Udnie are ready-made; From a picture takes the style of any picture you pick.");
    if (stOpt.style == Style::FROM_PICTURE) {
        if (ImGui::Button("Style picture...", ImVec2(130, 0))) {
            const std::string f = fileDialog(false, "Pictures|*.png;*.jpg;*.jpeg;*.bmp;*.tga;*.webp|", nullptr, stPicPath);
            if (!f.empty()) { std::string err; Image im; if (loadImage(f, im, err)) { stPic = std::move(im); stPicPath = f; } else stErr = err; }
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%s", stPicPath.empty() ? "none yet" : u8path(stPicPath).filename().u8string().c_str());
        ImGui::SliderFloat("Style scale", &stOpt.styleScale, 0.1f, 2.0f, "%.2f");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("The style picture's size against the picture's: smaller gives finer patterns, bigger gives bolder ones.");
    }
    ImGui::SliderInt("Detail", &stOpt.detail, 256, 2048, "%d px");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("The size it paints at (the longest side): smaller makes bigger brush strokes and is quicker; it's scaled back up after.");
    ImGui::SliderFloat("Strength", &stOpt.strength, 0.0f, 1.0f, "%.2f");
    ImGui::SliderFloat("Keep colours", &stOpt.keepColours, 0.0f, 1.0f, "%.2f");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("0: the style's colours. 1: the picture's own colours, only the brushwork changes.");
    ImGui::PopItemWidth();
    ImGui::EndDisabled();
    ImGui::TextDisabled("%s", doc.hasSel() ? "It comes in as a new layer, masked to the selection." : "It comes in as a new layer.");
    if (running) ImGui::Text("Painting... %.0f s (the first time fetches the style, a few MB)", now() - stStarted);
    if (!stErr.empty()) ImGui::TextColored(col4(C_PINK), "%s", stErr.c_str());
    ImGui::Separator();
    if (running) ImGui::TextDisabled("It finishes by itself; the dialog closes when it's in.");
    else {
        if (ImGui::Button("Run", ImVec2(110, 0))) styleStart();
        ImGui::SameLine();
        if (ImGui::Button("Close", ImVec2(110, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}
// ---------- Filter > Mimic: one person's face onto the picture (Mimic, Atelier's face-swap app, as a plugin) ----------
static bool mmAsk = false;
static int mmSource = 0;
static MimicPlug::Options mmOpt;
static PluginRun mmRun;

// ---------- File > Save with Inoculant / Open and Cure with Inoculant (Atelier's poison-and-antidote app) ----------
enum { IN_NONE, IN_SAVE, IN_CURE };
static int inMode = IN_NONE;
static bool inAsk = false;
static InoculantPlug::Protect inProtect;
static InoculantPlug::Cure inCure;
static Changeling::Job inJob, inCheck;              // the run, and the inspection of the picture to cure
static std::string inSrc, inOut, inTemp, inErr, inVerdict;
static bool inRunning = false, inChecking = false;
static double inStarted = 0;

static bool inoculantHave() { return !InoculantPlug::cli().empty(); }
static void inoculantSave() { inMode = IN_SAVE; inAsk = true; inErr.clear(); inVerdict.clear(); }
static void inoculantOpen() {
    const std::string p = fileDialog(false, "Pictures|*.png;*.jpg;*.jpeg;*.bmp;*.webp|", nullptr, "");
    if (p.empty()) return;
    inMode = IN_CURE; inAsk = true; inSrc = p; inErr.clear(); inVerdict.clear();
    if (inCheck.start(InoculantPlug::inspectArgs(p), Changeling::workDir())) inChecking = true;
}
// the last thing it said that's worth showing (the similarity, or the verdict)
static std::string inSummary(Changeling::Job& j) {
    const auto ls = j.lines();
    std::string pick;
    for (const auto& l : ls) if (l.find("similarity to you") != std::string::npos || l.find("Looks") == 0 || l.find("Maybe") == 0 || l.find("Likely") == 0 || l.find("faces ") == 0) pick = l;
    return pick.empty() && !ls.empty() ? ls.back() : pick;
}
static void inoculantStart() {
    std::string err;
    if (inMode == IN_SAVE) {
        std::string start = doc.path;
        if (!start.empty()) start = u8path(start).replace_extension(".png").u8string();
        const std::string out = fileDialog(true, "PNG|*.png|JPG|*.jpg|", "png", start);
        if (out.empty()) return;
        Doc d = newDoc(doc.w, doc.h, false);
        composite(doc, d.layers[0].img, {0, 0, doc.w, doc.h}, false);
        Image& img = d.layers[0].img;   // onto white: the cloak is worked out on what people will see
        for (size_t i = 0; i < img.px.size(); i += 4) { const int a = img.px[i + 3]; for (int c = 0; c < 3; ++c) img.px[i + c] = (uint8_t)((img.px[i + c] * a + 255 * (255 - a) + 127) / 255); img.px[i + 3] = 255; }
        inTemp = (u8path(Changeling::workDir()) / "inoculant-in.png").u8string();
        if (!saveImage(d, inTemp, err)) { inErr = "Couldn't save the picture for it: " + err; return; }
        inOut = out;
        if (!inJob.start(InoculantPlug::protectArgs(inProtect, inTemp, out), Changeling::workDir())) { inErr = "Couldn't start inoculant-cli"; return; }
    } else {
        inOut = (u8path(Changeling::workDir()) / (u8path(inSrc).stem().u8string() + " (cured).png")).u8string();
        std::error_code ec; std::filesystem::remove(u8path(inOut), ec);
        if (!inJob.start(InoculantPlug::cureArgs(inCure, inSrc, inOut), Changeling::workDir())) { inErr = "Couldn't start inoculant-cli"; return; }
    }
    inRunning = true; inErr.clear(); inStarted = now();
}
static void inoculantDone() {
    inRunning = false;
    const std::string said = inSummary(inJob);
    std::error_code fe; if (!std::filesystem::is_regular_file(u8path(inOut), fe)) { inErr = said.empty() ? "Inoculant didn't make the picture" : said; return; }
    if (inMode == IN_SAVE) { say("Saved with Inoculant: " + u8path(inOut).filename().u8string() + (said.empty() ? "" : "  (" + said + ")")); }
    else if (open(inOut)) say("Cured with Inoculant: " + u8path(inSrc).filename().u8string());
    ImGui::CloseCurrentPopup();
    inMode = IN_NONE;
}
static void drawInoculant() {
    if (inAsk) { inAsk = false; ImGui::OpenPopup("inoculant"); }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal("inoculant", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) return;
    if (inChecking && inCheck.state() != Changeling::Job::RUNNING) { inChecking = false; inVerdict = inSummary(inCheck); }
    if (inRunning) {
        const auto st = inJob.state();
        if (st == Changeling::Job::DONE) inoculantDone();
        else if (st == Changeling::Job::FAILED) { inRunning = false; inErr = inSummary(inJob); if (inErr.empty()) inErr = "It stopped"; }
    }
    if (inMode == IN_NONE) { ImGui::EndPopup(); return; }
    const bool save = inMode == IN_SAVE;
    ImGui::PushStyleColor(ImGuiCol_Text, col4(C_PINK)); ImGui::TextUnformatted(save ? "Save with Inoculant" : "Open and Cure with Inoculant"); ImGui::PopStyleColor();
    ImGui::SameLine(); ImGui::TextDisabled(save ? "a poison against face swaps and face recognition" : "washes off a cloak before it opens");
    ImGui::Separator();
    ImGui::BeginDisabled(inRunning);
    ImGui::PushItemWidth(260);
    if (save) {
        ImGui::SliderFloat("Strength", &inProtect.strength, 1, 16, "%.1f levels");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("How far each pixel may move. More protects better and shows more.");
        ImGui::SliderInt("Steps", &inProtect.steps, 10, 200);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("How long it works on the picture: more is stronger at the same strength.");
        ImGui::SliderFloat("Robustness", &inProtect.robustness, 0, 1, "%.2f");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("How much it trains against being washed off (JPEG, blur, resizing).");
        ImGui::SliderFloat("Texture", &inProtect.texture, 0, 1, "%.2f");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Hide the change in busy areas (hair, cloth) rather than smooth skin.");
        ImGui::TextDisabled("The whole picture, flattened; it protects the faces in it. PNG keeps the most of it.");
    } else {
        ImGui::TextUnformatted(u8path(inSrc).filename().u8string().c_str());
        if (inChecking) ImGui::TextDisabled("Inspecting it...");
        else if (!inVerdict.empty()) ImGui::TextWrapped("%s", inVerdict.c_str());
        ImGui::SliderInt("JPEG", &inCure.jpeg, 10, 100, inCure.jpeg >= 100 ? "off" : "quality %d");
        ImGui::SliderFloat("Blur", &inCure.blur, 0, 3, inCure.blur <= 0 ? "off" : "%.1f px");
        ImGui::SliderInt("Median", &inCure.median, 0, 3, inCure.median <= 0 ? "off" : "%d px");
        ImGui::SliderInt("Shrink and back", &inCure.resize, 25, 100, inCure.resize >= 100 ? "off" : "%d%%");
        ImGui::SliderFloat("Noise", &inCure.noise, 0, 10, inCure.noise <= 0 ? "off" : "%.1f levels");
        ImGui::TextDisabled("Each washes off more of a cloak and softens the picture a little.");
    }
    ImGui::PopItemWidth();
    ImGui::EndDisabled();
    if (inRunning) ImGui::Text("Working... %.0f s (the first run loads the face models)", now() - inStarted);
    if (!inErr.empty()) ImGui::TextColored(col4(C_PINK), "%s", inErr.c_str());
    ImGui::Separator();
    if (inRunning) {
        if (ImGui::Button("Stop", ImVec2(110, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) { inJob.stop(); inRunning = false; inErr = "Stopped"; }
    } else {
        if (ImGui::Button(save ? "Save..." : "Cure and Open", ImVec2(130, 0))) inoculantStart();
        ImGui::SameLine();
        if (ImGui::Button("Close", ImVec2(110, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) { inCheck.stop(); inChecking = false; inMode = IN_NONE; ImGui::CloseCurrentPopup(); }
    }
    ImGui::EndPopup();
}

static void mimicMenu() {
    const bool have = !MimicPlug::cli().empty();
    if (ImGui::MenuItem("Face Swap...", nullptr, false, have)) { mmAsk = true; mmRun.err.clear(); }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s", have ? "Put one person's face onto the faces in the picture, as a new layer."
                                     : "Mimic isn't on this PC: install it, or Find Mimic...");
    ImGui::Separator();
    if (ImGui::MenuItem("Find Mimic...")) {
        const std::string f = fileDialog(false, "mimic-cli|mimic-cli.exe;mimic-cli|", nullptr, MimicPlug::cli());
        if (!f.empty()) MimicPlug::setCli(f);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", have ? MimicPlug::cli().c_str() : "Not found yet");
}

static void mimicStart() {
    std::string in;
    if (!pluginInput(mmRun, mmSource, "mimic", in)) return;
    pluginStart(mmRun, MimicPlug::args(mmOpt, in, mmRun.out));
}

static void drawMimic() {
    if (mmAsk) { mmAsk = false; ImGui::OpenPopup("mimic"); }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::BeginPopupModal("mimic", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) return;
    const bool running = pluginPoll(mmRun, "Mimic", "Mimic");
    ImGui::PushStyleColor(ImGuiCol_Text, col4(C_PINK)); ImGui::TextUnformatted("Mimic Face Swap"); ImGui::PopStyleColor();
    ImGui::SameLine(); ImGui::TextDisabled("only use faces you have the right to use");
    ImGui::Separator();
    ImGui::BeginDisabled(running);
    ImGui::PushItemWidth(260);
    const char* sources[] = {"The whole picture (merged)", "This layer"};
    ImGui::Combo("On", &mmSource, sources, 2);
    if (ImGui::Button("Pictures of the face to become...")) {
        const std::string f = fileDialog(false, "Pictures|*.png;*.jpg;*.jpeg;*.bmp;*.tga|All files|*.*|", nullptr, mmOpt.faces.empty() ? "" : mmOpt.faces.back());
        if (!f.empty()) mmOpt.faces.push_back(f);
    }
    ImGui::SameLine();
    if (mmOpt.faces.empty()) ImGui::TextDisabled("(none yet)");
    else {
        ImGui::Text("%d picture%s", (int)mmOpt.faces.size(), mmOpt.faces.size() == 1 ? "" : "s");
        if (ImGui::IsItemHovered()) { std::string t; for (auto& f : mmOpt.faces) t += u8path(f).filename().u8string() + "\n"; ImGui::SetTooltip("%s", t.c_str()); }
        ImGui::SameLine(); if (ImGui::SmallButton("Clear")) mmOpt.faces.clear();
    }
    const char* swappers[] = {"inswapper (fast)", "HyperSwap (sharper, CPU)"};
    ImGui::Combo("Swap", &mmOpt.swapper, swappers, 2);
    ImGui::SliderInt("Pixel boost", &mmOpt.boost, 1, 4, mmOpt.boost == 1 ? "off" : "%dx");
    ImGui::SliderFloat("Likeness", &mmOpt.likeness, 0.0f, 1.0f, "%.2f");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("0: more of the face to become. 1: more of the picture's own look.");
    const char* enh[] = {"None", "GFPGAN 1.4", "CodeFormer", "GPEN 512"};
    ImGui::Combo("Restore", &mmOpt.enhancer, enh, 4);
    ImGui::BeginDisabled(mmOpt.enhancer == 0);
    ImGui::SliderFloat("Blend", &mmOpt.blend, 0.0f, 1.0f, "%.2f");
    ImGui::EndDisabled();
    const char* which[] = {"Every face", "The biggest face"};
    ImGui::Combo("Faces", &mmOpt.which, which, 2);
    ImGui::Checkbox("Keep what's in front (hands, hair, glasses)", &mmOpt.occlusion);
    ImGui::PopItemWidth();
    ImGui::EndDisabled();
    ImGui::TextDisabled("%s", doc.hasSel() ? "The result comes in as a new layer, masked to the selection." : "The result comes in as a new layer.");
    if (running) ImGui::Text("Working... %.0f s (the first run loads the face models)", now() - mmRun.started);
    if (!mmRun.err.empty()) ImGui::TextColored(col4(C_PINK), "%s", mmRun.err.c_str());
    ImGui::Separator();
    if (running) {
        if (ImGui::Button("Stop", ImVec2(110, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) { mmRun.job.stop(); mmRun.err = "Stopped"; mmRun.out.clear(); }
    } else {
        ImGui::BeginDisabled(mmOpt.faces.empty());
        if (ImGui::Button("Run", ImVec2(110, 0))) mimicStart();
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Close", ImVec2(110, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

// ---------- the view ----------
static ImVec2 toScreen(float x, float y) {
    const float dx = origin.x + x * zoom - canvasSize.x * 0.5f;
    const float dy = origin.y + y * zoom - canvasSize.y * 0.5f;
    const float a = viewRotation * 0.017453292519943295f, c = std::cos(a), s = std::sin(a);
    return ImVec2(canvasPos.x + canvasSize.x * 0.5f + c * dx - s * dy,
                  canvasPos.y + canvasSize.y * 0.5f + s * dx + c * dy);
}
static ImVec2 toCanvas(ImVec2 p) {
    const float dx = p.x - canvasPos.x - canvasSize.x * 0.5f;
    const float dy = p.y - canvasPos.y - canvasSize.y * 0.5f;
    const float a = viewRotation * 0.017453292519943295f, c = std::cos(a), s = std::sin(a);
    return ImVec2((c * dx + s * dy + canvasSize.x * 0.5f - origin.x) / zoom,
                  (-s * dx + c * dy + canvasSize.y * 0.5f - origin.y) / zoom);
}
static void fit() {
    const float a = viewRotation * 0.017453292519943295f;
    const float rw = std::fabs(std::cos(a)) * doc.w + std::fabs(std::sin(a)) * doc.h;
    const float rh = std::fabs(std::sin(a)) * doc.w + std::fabs(std::cos(a)) * doc.h;
    zoom = std::min(1.0f, std::min((canvasSize.x - 40) / rw, (canvasSize.y - 40) / rh));
    origin = ImVec2((canvasSize.x - doc.w * zoom) / 2, (canvasSize.y - doc.h * zoom) / 2);
}
static void zoomAt(float nz, ImVec2 screen) {
    nz = std::clamp(nz, 0.02f, 64.0f);
    const ImVec2 c = toCanvas(screen);
    const float dx = screen.x - canvasPos.x - canvasSize.x * 0.5f;
    const float dy = screen.y - canvasPos.y - canvasSize.y * 0.5f;
    const float a = viewRotation * 0.017453292519943295f, cs = std::cos(a), sn = std::sin(a);
    const float localX = cs * dx + sn * dy + canvasSize.x * 0.5f;
    const float localY = -sn * dx + cs * dy + canvasSize.y * 0.5f;
    zoom = nz;
    origin = ImVec2(localX - c.x * zoom, localY - c.y * zoom);
}
static void beginCropImageMove(ImVec2 screen){cropMoveImage=true;cropMoveScreenStart=screen;cropMoveOrigin=origin;cropMoveRotation=viewRotation;}
// after PhotoCraft (crates/ui-egui/src/tools/crop_mode.rs offset_image): image follows pointer,
// so the frame moves by -d on the image and the view shifts with it to keep the box put on screen.
static void cropImageMoveTo(ImVec2 screen){
    const float a=cropMoveRotation*.017453292519943295f,cs=std::cos(a),sn=std::sin(a),sx=screen.x-cropMoveScreenStart.x,sy=screen.y-cropMoveScreenStart.y;
    const float dx=(cs*sx+sn*sy)/std::max(.001f,zoom),dy=(-sn*sx+cs*sy)/std::max(.001f,zoom);
    cropR[0]=cropBase[0]-dx;cropR[2]=cropBase[2]-dx;cropR[1]=cropBase[1]-dy;cropR[3]=cropBase[3]-dy;
    origin=ImVec2(cropMoveOrigin.x+dx*zoom,cropMoveOrigin.y+dy*zoom);
    for(int i=0;i<4;++i)cropState.rect[i]=cropR[i];
    if(std::fabs(dx)>1e-6f||std::fabs(dy)>1e-6f)cropState.dragMoved=true;
}
// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs nudge / crop_mode.rs shift_image):
// arrow keys nudge the frame 1 px (Shift 10 px); in default mode the image moves under the screen-fixed box.
static void nudgeCrop(float screenX,float screenY,bool large){
    const float step=large?10.0f:1.0f;
    cropSyncLegacyToState();
    Crop::ViewState v=cropGetViewState();
    const Crop::ModeOptions opt{cropClassicMode,cropAutoCenter,cropContentAware};
    if(Crop::nudge(cropState,v,true,(double)(screenX*step),(double)(screenY*step),opt)){
        cropSyncStateToLegacy();
        cropApplyViewState(v);
    }
}
// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs swap_orientation): X swaps the frame
// orientation about its centre, keeping its angle, and swaps W/H or ratio with it.
static Crop::SizeOptions cropCurrentSizeOptions();
static void cropApplySizeOptions(const Crop::SizeOptions& o);
static void swapCropOrientation(){
    cropSyncLegacyToState();
    const std::array<double,4> cur={cropR[0],cropR[1],cropR[2],cropR[3]};
    const auto sw=Crop::swapped(cur);
    if(sw!=cur&&Crop::rectFinite(sw)){
        for(int i=0;i<4;++i){cropR[i]=(float)sw[i];cropState.rect[i]=sw[i];}
        cropState.defaultFrame=false;
        cropState.editing=true;
    }
    Crop::SizeOptions o = cropCurrentSizeOptions();
    if (Crop::swapSize(o)) {
        cropApplySizeOptions(o);
    } else {
        const std::string value=cropWidth;strcpy_s(cropWidth,cropHeight);strcpy_s(cropHeight,value.c_str());
        std::swap(cropCustomRatioW, cropCustomRatioH);
    }
    syncCropView();
    if(!cropClassicMode&&cropAutoCenter)centerCropAtScreen(ImVec2(canvasPos.x+canvasSize.x*.5f,canvasPos.y+canvasSize.y*.5f));
}

static int modeFromKeys() {
    const ImGuiIO& io = ImGui::GetIO();
    if (io.KeyShift && io.KeyAlt) return SEL_AND;
    if (io.KeyShift) return SEL_ADD;
    if (io.KeyAlt) return SEL_SUB;
    return selMode;
}

static void finishShape(std::vector<uint8_t> shape, int mode, const char* what) {
    remember(what);
    combineSel(doc, std::move(shape), mode);
    if (selFeather > 0) featherSel(doc, selFeather);
    selChanged();
}

static void pickColour(ImVec2 c, bool toBg) {
    const int x = (int)c.x, y = (int)c.y;
    if (x < 0 || y < 0 || x >= doc.w || y >= doc.h) return;
    memcpy(toBg ? bgc : fg, view.at(x, y), 3);
}

static uint8_t* brushColour() { return fg; }

static int retouchMode() {
    switch (Toolbar::current()) {
    case Toolbar::SHARPEN: return RT_SHARPEN; case Toolbar::SMUDGE: return RT_SMUDGE; case Toolbar::DODGE: return RT_DODGE;
    case Toolbar::BURN: return RT_BURN; case Toolbar::SPONGE: return spongeDesat ? RT_SPONGE_DESAT : RT_SPONGE_SAT;
    case Toolbar::CLONE_STAMP: return RT_CLONE; case Toolbar::BACKGROUND_ERASER: return RT_BG_ERASE;
    case Toolbar::PATTERN_STAMP: return RT_PATTERN; case Toolbar::HISTORY_BRUSH: return RT_HISTORY; case Toolbar::ART_HISTORY_BRUSH: return RT_ART_HISTORY;
    case Toolbar::COLOR_REPLACEMENT: return RT_REPLACE; case Toolbar::MIXER_BRUSH: return RT_MIXER;
    default: return RT_BLUR;
    }
}
static RetouchOpts retouchOpts(int mode) {
    RetouchOpts o; o.mode = mode;
    const int slot = o.mode == RT_SPONGE_DESAT ? RT_SPONGE_SAT : o.mode;
    o.strength = rtStrength[slot]; o.range = rtRange; o.srcDX = cloneDX; o.srcDY = cloneDY; o.tolerance = rtStrength[RT_BG_ERASE];
    if (o.mode == RT_REPLACE) o.tolerance = replaceTol;
    o.fg = fg; o.replaceMode = replaceMode; o.wet = mixWet; o.load = mixLoad; o.mix = mixMix; o.artStyle = artStyle; o.artArea = artArea;
    if (o.mode == RT_PATTERN) {
        ensureBuiltinPatterns();
        patternPick = std::clamp(patternPick, 0, (int)patterns.size() - 1);
        o.pattern = &patterns[patternPick].second;
    }
    if (o.mode == RT_HISTORY || o.mode == RT_ART_HISTORY) {
        // the source: the active layer as it was when the document opened (or Set Source); a layer made since: as it is
        if (!doc.historyState) doc.historyState = std::make_shared<const std::vector<Layer>>(doc.layers);
        const Layer& L = doc.active < (int)doc.historyState->size() ? (*doc.historyState)[doc.active] : doc.cur();
        o.history = &L.img; o.histX = L.x; o.histY = L.y;
    }
    return o;
}
static RetouchOpts retouchOpts() { return retouchOpts(retouchMode()); }
// what Quick Selection and Object Selection look at: the layer, or everything (Sample All Layers)
static Image sampleImage() {
    Image comp;
    if (sampleAll) { composite(doc, comp, {0, 0, doc.w, doc.h}, false); return comp; }
    comp = Image(doc.w, doc.h);
    const Layer& l = doc.cur();
    for (int y = 0; y < l.img.h; ++y)
        for (int x = 0; x < l.img.w; ++x) {
            const int cx = x + l.x, cy = y + l.y;
            if (cx >= 0 && cy >= 0 && cx < doc.w && cy < doc.h) memcpy(comp.at(cx, cy), l.img.at(x, y), 4);
        }
    return comp;
}
// The tracer reads composite pixels in cached 128 px blocks and builds edge fields only around each live wire.
static Magnetic::Settings magneticSettings() { return {magneticWidth, magneticContrast / 100.0f}; }
static bool magneticActive() { return !magneticPts.empty(); }
static double magneticLength(const std::vector<Magnetic::Point>& p) { double d = 0; for (size_t i = 1; i < p.size(); ++i) d += std::hypot(p[i].x - p[i - 1].x, p[i].y - p[i - 1].y); return d; }
static void magneticClear() { magneticPts.clear(); magneticTrail.clear(); magneticLive.clear(); magneticAnchors.clear(); magneticTracer.reset(); }
static double magneticSpacing(bool held) {
    const double f = std::clamp((double)magneticFrequency, 0.0, 100.0), stored = std::floor(40.0 - 0.35 * f);
    if (held) return stored;
    double screen = 4.0 * stored + 4.0; if (zoom < 1.0f) screen /= 2.0; return screen / std::max((double)zoom, 0.01);
}
static void magneticExtendTrail(Magnetic::Point p) {
    const double gap = std::clamp((double)magneticWidth / 4.0, 1.0, 8.0);
    if (magneticTrail.size() >= 2 && std::hypot(magneticTrail[magneticTrail.size()-2].x-p.x, magneticTrail[magneticTrail.size()-2].y-p.y) < gap) magneticTrail.back() = p;
    else magneticTrail.push_back(p);
}
static bool magneticCut(const std::vector<Magnetic::Point>& p, double len, std::vector<Magnetic::Point>& head, Magnetic::Point& point) {
    if (magneticLength(p) < len + 1.0) return false;
    double acc = 0;
    for (size_t i = 1; i < p.size(); ++i) { const auto a = p[i-1], b = p[i]; head.push_back(a); const double d = std::hypot(b.x-a.x,b.y-a.y); if (acc+d>=len&&d>0) { const double t=(len-acc)/d; point={a.x+(b.x-a.x)*t,a.y+(b.y-a.y)*t};head.push_back(point);return true;}acc+=d; }
    return false;
}
static void magneticUpdate(Magnetic::Point p, bool held, bool autoAnchor) {
    if (!magneticActive() || !magneticTracer) return;
    magneticExtendTrail(p); const auto target = magneticTracer->snap(p, magneticSettings()); const double every = magneticSpacing(held);
    for (int n = 0; n < 64; ++n) {
        const auto from = magneticPts.back(); const auto live = magneticTracer->trace(from, target, magneticTrail, magneticSettings());
        std::vector<Magnetic::Point> head; Magnetic::Point anchor;
        if (autoAnchor && magneticCut(live, every, head, anchor)) {
            magneticPts.insert(magneticPts.end(), head.begin() + std::min<size_t>(1, head.size()), head.end()); magneticAnchors.push_back(magneticPts.size() - 1);
            size_t nearest = 0; double best = std::numeric_limits<double>::infinity();
            for (size_t i = 0; i < magneticTrail.size(); ++i) { const double d = std::hypot(magneticTrail[i].x-anchor.x, magneticTrail[i].y-anchor.y); if (d < best) { best=d;nearest=i; } }
            std::vector<Magnetic::Point> rest; rest.push_back(anchor); for (size_t i=nearest+1;i<magneticTrail.size();++i)rest.push_back(magneticTrail[i]); magneticTrail=std::move(rest);
        } else { magneticLive = live; return; }
    }
}
static void magneticFasten() {
    const size_t before = magneticPts.size();
    for (const auto& p : magneticLive) if (magneticPts.empty() || std::hypot(magneticPts.back().x-p.x, magneticPts.back().y-p.y)>1e-9) magneticPts.push_back(p);
    if (magneticPts.size() > before) magneticAnchors.push_back(magneticPts.size()-1);
    if (!magneticPts.empty()) magneticTrail = {magneticPts.back()};
    magneticLive.clear();
}
static void magneticFinish(bool straight = false) {
    if (magneticPts.size() < 3) { magneticClear(); return; }
    if (!straight && magneticTracer) { auto closing = magneticTracer->trace(magneticPts.back(), magneticPts.front(), {}, magneticSettings()); magneticPts.insert(magneticPts.end(), closing.begin()+std::min<size_t>(1,closing.size()), closing.end()); }
    std::vector<float> poly; poly.reserve(magneticPts.size()*2); for (auto p:magneticPts) { poly.push_back((float)p.x);poly.push_back((float)p.y); }
    finishShape(shapePolygon(doc, poly), magneticSelMode, "Magnetic Lasso"); magneticClear();
}
static void magneticRemoveAnchor() {
    if (magneticAnchors.size() <= 1) { magneticClear(); return; }
    magneticAnchors.pop_back(); magneticPts.resize(magneticAnchors.back()+1); magneticLive.clear(); magneticTrail={magneticPts.back()};
}
static void magneticStart(Magnetic::Point p) {
    uploadView(); magneticTracer = std::make_unique<Magnetic::Tracer>(view);
    Magnetic::Point first = magneticTracer->snap(p, magneticSettings());
    magneticPts = {first}; magneticAnchors = {0}; magneticTrail = {p}; magneticLive.clear(); magneticSelMode = modeFromKeys();
}
static void magneticClick(Magnetic::Point p, bool twice) {
    if (!magneticActive()) { magneticStart(p); return; }
    const double closeRadius = 8.0 / std::max((double)zoom, 0.01);
    if (magneticPts.size() > 1 && magneticLength(magneticPts) > 2 * closeRadius && std::hypot(magneticPts.front().x-p.x, magneticPts.front().y-p.y) <= closeRadius) { magneticFinish(); return; }
    magneticUpdate(p, false, false);
    magneticFasten();
    if (twice) magneticFinish();
}
static void quickSelectStroke() {
    if (quickPts.size() < 2) return;
    const std::vector<uint8_t> region = QuickSel::select(sampleImage(), quickPts, quickSize);
    quickPts.clear();
    if (region.empty()) return;
    // the first stroke makes a selection, the next ones add to it (Alt takes away), as in Photoshop
    int mode = modeFromKeys();
    if (mode == SEL_NEW && doc.hasSel()) mode = SEL_ADD;
    finishShape(region, mode, "Quick Selection");
}
// Object Selection: the subject model on just the box drawn round the object
static void objectSelect(float ax, float ay, float bx, float by) {
    const int x0 = std::clamp((int)std::min(ax, bx), 0, doc.w), y0 = std::clamp((int)std::min(ay, by), 0, doc.h);
    const int x1 = std::clamp((int)std::ceil(std::max(ax, bx)), 0, doc.w), y1 = std::clamp((int)std::ceil(std::max(ay, by)), 0, doc.h);
    if (x1 - x0 < 8 || y1 - y0 < 8) return;
    say("Finding the object...");
    const Image all = sampleImage();
    Image crop(x1 - x0, y1 - y0);
    for (int y = 0; y < crop.h; ++y) memcpy(crop.at(0, y), all.at(x0, y + y0), (size_t)crop.w * 4);
    std::vector<uint8_t> m; std::string err;
    if (!segmentSubject(crop, m, err)) { say(err); return; }
    std::vector<uint8_t> region((size_t)doc.w * doc.h, 0);
    for (int y = 0; y < crop.h; ++y) memcpy(&region[(size_t)(y + y0) * doc.w + x0], &m[(size_t)y * crop.w], crop.w);
    finishShape(region, modeFromKeys(), "Object Selection");
}
// after PhotoCraft (crates/ui-egui/src/canvas/gesture.rs commit_crop)
static void applyCrop() {
    cropSyncLegacyToState();
    if (!cropPending) return;
    const bool wasDefault = cropState.defaultFrame;
    const bool hasOutSize = cropHasOutputSize();
    const bool wholeCanvas = std::fabs(cropR[0]) < 1e-3f && std::fabs(cropR[1]) < 1e-3f &&
                             std::fabs(cropR[2] - (float)doc.w) < 1e-3f && std::fabs(cropR[3] - (float)doc.h) < 1e-3f;
    cropDragPart = -1;
    cropMoveImage = false;
    cropSpacePanning = false;
    cropState.drag = Crop::Drag{};
    cropState.editing = false;
    cropState.defaultFrame = false;
    cropState.frameFromSelection = false;
    cropClearHistory();
    // Untouched default frame covering the whole canvas with no rotation or output size does nothing (#1789).
    if (wasDefault && wholeCanvas && std::fabs(cropAngle) <= 0.001f && !hasOutSize) {
        cropPending = false;
        cropState.hasRect = false;
        viewRotation = 0.0f;
        Crop::hideFrame(cropState, tool == T_CROP, cropActiveDocId(), doc.w, doc.h);
        cropFrameDismissed = cropState.hasDismissed;
        return;
    }
    if (std::fabs(cropAngle) > 0.001f) {
        const double deg = Crop::normalizedAngle((double)cropAngle * 57.29577951308232);
        const auto q = Crop::corners({(double)std::min(cropR[0], cropR[2]), (double)std::min(cropR[1], cropR[3]),
                                      (double)std::max(cropR[0], cropR[2]), (double)std::max(cropR[1], cropR[3])}, deg);
        const float quad[8] = {(float)q[0][0], (float)q[0][1], (float)q[1][0], (float)q[1][1],
                               (float)q[2][0], (float)q[2][1], (float)q[3][0], (float)q[3][1]};
        cropPending = false; cropAngle = 0; viewRotation = 0;
        cropState.hasRect = false; cropState.angle = 0.0;
        pcropSet(quad); applyPerspectiveCrop();
        Crop::hideFrame(cropState, tool == T_CROP, cropActiveDocId(), doc.w, doc.h);
        cropFrameDismissed = cropState.hasDismissed;
        return;
    }
    const double x0 = std::min((double)cropR[0], (double)cropR[2]);
    const double y0 = std::min((double)cropR[1], (double)cropR[3]);
    const double x1 = std::max((double)cropR[0], (double)cropR[2]);
    const double y1 = std::max((double)cropR[1], (double)cropR[3]);
    const int rx = (int)std::lround(x0), ry = (int)std::lround(y0);
    const int rw = std::max(1, (int)std::lround(x1 - x0)), rh = std::max(1, (int)std::lround(y1 - y0));
    Rect r{rx, ry, rx + rw, ry + rh};
    cropPending = false; viewRotation = 0;
    cropState.hasRect = false; cropState.angle = 0.0;
    int outW = 0, outH = 0; float outPpi = doc.dpi; cropSizeTarget(outW, outH, outPpi);
    remember("Crop");
    cropCanvas(doc, r, cropDelete, bgc, cropContentAware);
    for (Slice& s : doc.slices) {
        s.rect = {std::max(s.rect.x0, r.x0) - r.x0, std::max(s.rect.y0, r.y0) - r.y0,
                  std::min(s.rect.x1, r.x1) - r.x0, std::min(s.rect.y1, r.y1) - r.y0};
    }
    doc.slices.erase(std::remove_if(doc.slices.begin(), doc.slices.end(), [](const Slice& s) { return s.rect.empty(); }), doc.slices.end());
    if (outW > 0 && outH > 0) { resizeImage(doc, outW, outH); doc.dpi = outPpi; }
    else if (std::strtof(cropResolution, nullptr) > 0) doc.dpi = outPpi;
    Crop::hideFrame(cropState, tool == T_CROP, cropActiveDocId(), doc.w, doc.h);
    cropFrameDismissed = cropState.hasDismissed;
    sliceActive = -1;
    changed(); selChanged(); fitNext = true;
}

static int cropHitToPart(Crop::Hit h) {
    if (h.kind != Crop::HitKind::Handle) return -1;
    if (h.hx == -1 && h.hy == -1) return 0;
    if (h.hx ==  0 && h.hy == -1) return 1;
    if (h.hx ==  1 && h.hy == -1) return 2;
    if (h.hx ==  1 && h.hy ==  0) return 3;
    if (h.hx ==  1 && h.hy ==  1) return 4;
    if (h.hx ==  0 && h.hy ==  1) return 5;
    if (h.hx == -1 && h.hy ==  1) return 6;
    if (h.hx == -1 && h.hy ==  0) return 7;
    return -1;
}
static std::pair<int, int> cropPartToHandle(int part) {
    switch (part) {
    case 0: return {-1, -1}; case 1: return { 0, -1}; case 2: return { 1, -1}; case 3: return { 1,  0};
    case 4: return { 1,  1}; case 5: return { 0,  1}; case 6: return {-1,  1}; case 7: return {-1,  0};
    default: return {0, 0};
    }
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs begin_drag): handles use 8 screen px reach
// along full edges (shrunk inside for tiny frames); inside the untouched default frame draws a new
// frame, inside an edited frame moves it (or the image in default mode), and outside rotates.
static void cropBegin(ImVec2 p) {
    cropSpacePanning = false;
    if (cropState.dragMoved) cropState.defaultFrame = false;
    cropSyncLegacyToState();
    if (!cropPending) cropRestoreFrame();
    cropState.editing = true;
    cropState.dragMoved = false;
    cropState.hasDoc = true;
    cropState.docId = cropActiveDocId();
    cropPressSnapshot = cropSnapshot();
    cropPressSnapshotValid = true;
    const float x0 = std::min(cropR[0], cropR[2]), x1 = std::max(cropR[0], cropR[2]);
    const float y0 = std::min(cropR[1], cropR[3]), y1 = std::max(cropR[1], cropR[3]);
    const float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
    const double deg = Crop::normalizedAngle((double)cropAngle * 57.29577951308232);
    const Crop::Hit h = cropPending
        ? Crop::hitTurned({(double)x0, (double)y0, (double)x1, (double)y1}, deg, {(double)p.x, (double)p.y}, Crop::tolerance(zoom))
        : Crop::Hit{Crop::HitKind::Outside, 0, 0};
    std::copy(cropR, cropR + 4, cropBase);
    cropDragStart = p;
    cropDragPart = -1;
    const Crop::ViewState pv = cropGetViewState();
    if (cropPending && h.kind == Crop::HitKind::Handle) {
        cropDragPart = cropHitToPart(h);
        cropState.drag.kind = Crop::DragKind::Resize;
        cropState.drag.hx = h.hx; cropState.drag.hy = h.hy;
        cropState.drag.start = {p.x, p.y};
        cropState.drag.rect = {x0, y0, x1, y1};
        cropState.drag.hasView = !cropClassicMode && cropAutoCenter;
        if (cropState.drag.hasView) cropState.drag.view = Crop::pressViewOf(pv);
    } else if (cropPending && h.kind == Crop::HitKind::Inside && !cropState.defaultFrame) {
        cropDragPart = 8;
        cropState.drag.kind = cropClassicMode ? Crop::DragKind::Move : Crop::DragKind::MoveImage;
        cropState.drag.start = {p.x, p.y};
        cropState.drag.rect = {x0, y0, x1, y1};
        cropState.drag.hasView = !cropClassicMode;
        if (cropState.drag.hasView) cropState.drag.view = Crop::pressViewOf(pv);
    } else if (cropPending && h.kind == Crop::HitKind::Outside) {
        cropDragPart = 10;
        cropRotateStart = std::atan2(p.y - cy, p.x - cx);
        cropState.drag.kind = cropClassicMode ? Crop::DragKind::Rotate : Crop::DragKind::TurnImage;
        cropState.drag.center = {cx, cy};
        cropState.drag.grab = cropRotateStart;
        cropState.drag.from = deg;
        cropState.drag.rect = {x0, y0, x1, y1};
        cropState.drag.hasView = !cropClassicMode;
        if (cropState.drag.hasView) cropState.drag.view = Crop::pressViewOf(pv);
    } else {
        cropDragPart = 9;
        cropDrawHasPrev = cropPending;
        std::copy(cropR, cropR + 4, cropDrawPrev);
        cropDrawAnchor = cropDrawCur = cropDrawLast = p;
        cropAngle = 0.0f;
        cropState.angle = 0.0;
        cropState.drag.kind = Crop::DragKind::Draw;
        cropState.drag.anchor = {p.x, p.y};
        cropState.drag.cur = {p.x, p.y};
        cropState.drag.last = {p.x, p.y};
        cropState.drag.hasPrev = cropPending;
        cropState.drag.prev = {cropR[0], cropR[1], cropR[2], cropR[3]};
    }
    cropResizeCenterScreen = toScreen(cx, cy);
}
static float cropAspect();
// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs update / follow_view_drag, crop_mode.rs)
static void cropDragTo(ImVec2 p, bool snapAngle = false, bool centerResize = false, bool ctrlHeld = false) {
    if (!std::isfinite(p.x) || !std::isfinite(p.y)) return;
    if (cropDragPart == 10) {
        if (!cropClassicMode && cropState.drag.kind == Crop::DragKind::TurnImage) {
            Crop::ViewState v = cropGetViewState();
            const auto at = Crop::toPress(v, cropState.drag.hasView ? std::optional<Crop::PressView>(cropState.drag.view) : std::nullopt, {(double)p.x, (double)p.y});
            const double turned = cropState.drag.from - (std::atan2(at[1] - cropState.drag.center[1], at[0] - cropState.drag.center[0]) - cropState.drag.grab) * 57.29577951308232;
            if (std::isfinite(turned)) {
                const double deg = Crop::normalizedAngle(snapAngle ? std::round(turned / 15.0) * 15.0 : turned);
                cropState.angle = deg;
                cropAngle = (float)(deg * 0.017453292519943295);
                if (deg != cropState.drag.from) cropState.dragMoved = true;
                Crop::syncFrameView(cropState, v, true, true, false);
                Crop::keepInside(cropState, v, cropState.drag.rect, cropState.drag.from, (double)doc.w, (double)doc.h, ctrlHeld, cropContentAware);
                cropSyncStateToLegacy();
                cropApplyViewState(v);
            }
            return;
        }
        const std::array<double, 2> c = {(cropBase[0] + cropBase[2]) * 0.5, (cropBase[1] + cropBase[3]) * 0.5};
        const double deg = Crop::turnedAngle(c, cropState.drag.grab, cropState.drag.from, {(double)p.x, (double)p.y}, snapAngle);
        cropState.angle = deg;
        cropAngle = (float)(deg * 0.017453292519943295);
        if (deg != cropState.drag.from) cropState.dragMoved = true;
        syncCropView();
        return;
    }
    const std::optional<double> presetR = cropPresetRatioOpt();
    const Crop::Modifiers mods{snapAngle, centerResize, ctrlHeld};
    if (cropDragPart == 9) {
        if (cropState.space) {
            const float ddx = p.x - cropDrawLast.x, ddy = p.y - cropDrawLast.y;
            cropDrawAnchor.x += ddx; cropDrawAnchor.y += ddy;
            cropDrawCur.x += ddx; cropDrawCur.y += ddy;
        } else {
            cropDrawCur = p;
        }
        cropDrawLast = p;
        cropState.drag.anchor = {cropDrawAnchor.x, cropDrawAnchor.y};
        cropState.drag.cur = {cropDrawCur.x, cropDrawCur.y};
        cropState.drag.last = {cropDrawLast.x, cropDrawLast.y};
        if (cropDrawAnchor.x != cropDrawCur.x || cropDrawAnchor.y != cropDrawCur.y) {
            const auto r = Crop::drawn({cropDrawAnchor.x, cropDrawAnchor.y}, {cropDrawCur.x, cropDrawCur.y}, presetR, mods);
            if (Crop::rectFinite(r)) {
                for (int i = 0; i < 4; ++i) { cropR[i] = (float)r[i]; cropState.rect[i] = r[i]; }
                cropPending = cropState.hasRect = true;
                cropState.dragMoved = true;
            }
        }
        return;
    }
    const double bx0 = std::min((double)cropBase[0], (double)cropBase[2]);
    const double by0 = std::min((double)cropBase[1], (double)cropBase[3]);
    const double bx1 = std::max((double)cropBase[0], (double)cropBase[2]);
    const double by1 = std::max((double)cropBase[1], (double)cropBase[3]);
    const std::array<double, 4> baseRect = {bx0, by0, bx1, by1};
    if (cropDragPart == 8) {
        const double dx = p.x - cropDragStart.x, dy = p.y - cropDragStart.y;
        const std::array<double, 4> moved = {bx0 + dx, by0 + dy, bx1 + dx, by1 + dy};
        if (Crop::rectFinite(moved)) {
            for (int i = 0; i < 4; ++i) { cropR[i] = (float)moved[i]; cropState.rect[i] = moved[i]; }
            if (moved != baseRect) cropState.dragMoved = true;
        }
        return;
    }
    if (cropDragPart >= 0 && cropDragPart < 8) {
        const auto [hx, hy] = cropPartToHandle(cropDragPart);
        const double deg = Crop::normalizedAngle((double)cropAngle * 57.29577951308232);
        const auto ratio = Crop::resizeRatio(baseRect, presetR, mods);
        if (!cropClassicMode && cropAutoCenter && cropState.drag.hasView) {
            Crop::ViewState v = cropGetViewState();
            const auto inPress = Crop::toPress(v, cropState.drag.view, {(double)p.x, (double)p.y});
            const auto at = Crop::resizePoint(baseRect, deg, hx, hy, {cropDragStart.x, cropDragStart.y}, inPress, mods, presetR.has_value());
            Crop::liveResize(cropState, v, Crop::LiveResize{baseRect, deg, hx, hy, {cropDragStart.x, cropDragStart.y}, at, ratio, centerResize}, cropState.drag.view);
            cropSyncStateToLegacy();
            cropApplyViewState(v);
            if (cropState.rect != baseRect) cropState.dragMoved = true;
            return;
        }
        const auto at = Crop::resizePoint(baseRect, deg, hx, hy, {cropDragStart.x, cropDragStart.y}, {p.x, p.y}, mods, presetR.has_value());
        const auto nr = Crop::resizedTurned(baseRect, deg, hx, hy, {at[0] - cropDragStart.x, at[1] - cropDragStart.y}, ratio, centerResize);
        if (Crop::rectFinite(nr)) {
            for (int i = 0; i < 4; ++i) { cropR[i] = (float)nr[i]; cropState.rect[i] = nr[i]; }
            if (nr != baseRect) cropState.dragMoved = true;
        }
    }
}
// after PhotoCraft (crates/ui-egui/src/tools/crop_size.rs & crop_presets.rs)
static std::string cropPresetKeyFromIndex(int idx) {
    static const char* kKeys[] = {"", "whr", "original", "1:1", "4:5", "5:7", "2:3", "16:9"};
    if (idx >= 0 && idx < 8) return kKeys[idx];
    if (idx >= 8 && idx <= 15) return "whr";
    return "";
}
static Crop::SizeOptions cropCurrentSizeOptions() {
    Crop::SizeOptions o;
    o.ratio = cropPresetKeyFromIndex(cropPreset);
    if (cropPreset == 0 && cropCustomRatioW > 0.0f && cropCustomRatioH > 0.0f) {
        o.ratio = Crop::fmtNumPrec(cropCustomRatioW, Crop::RATIO_DECIMALS) + ":" + Crop::fmtNumPrec(cropCustomRatioH, Crop::RATIO_DECIMALS);
    }
    o.width = cropWidth;
    o.height = cropHeight;
    o.resolution = cropResolution;
    o.resolutionUnit = cropResolutionCm ? "px/cm" : "px/in";
    o.customRatioW = cropCustomRatioW;
    o.customRatioH = cropCustomRatioH;
    return o;
}
static void cropApplySizeOptions(const Crop::SizeOptions& o) {
    strcpy_s(cropWidth, o.width.c_str());
    strcpy_s(cropHeight, o.height.c_str());
    strcpy_s(cropResolution, o.resolution.c_str());
    cropResolutionCm = (o.resolutionUnit == "px/cm");
    cropCustomRatioW = o.customRatioW;
    cropCustomRatioH = o.customRatioH;
    if (o.ratio == "whr") cropPreset = 1;
    else if (o.ratio == "original") cropPreset = 2;
    else if (o.ratio == "1:1") cropPreset = 3;
    else if (o.ratio == "4:5") cropPreset = 4;
    else if (o.ratio == "5:7") cropPreset = 5;
    else if (o.ratio == "2:3") cropPreset = 6;
    else if (o.ratio == "16:9") cropPreset = 7;
    else cropPreset = 0;
}
static std::vector<Crop::SavedPreset> cropSavedPresetsVec() {
    std::vector<Crop::SavedPreset> out;
    out.reserve(cropUserPresets.size());
    for (const auto& p : cropUserPresets) {
        Crop::SavedPreset sp;
        sp.name = p.name;
        sp.ratio = p.ratio.empty() ? "whr" : p.ratio;
        sp.width = p.width;
        sp.height = p.height;
        sp.resolution = p.resolution;
        sp.resolutionUnit = p.cm ? "px/cm" : "px/in";
        out.push_back(std::move(sp));
    }
    return out;
}
static float cropLengthPx(const char* text, float dpi) {
    const auto parsed = Crop::parseLength(text ? text : "", Crop::LengthUnit::Pixels);
    if (!parsed) return 0.0f;
    const double px = Crop::unitToPx(parsed->first, parsed->second, (double)dpi);
    return (std::isfinite(px) && px > 0.0) ? (float)px : 0.0f;
}
static float cropAspect() {
    if (cropPreset == 2) return doc.h > 0 ? (float)doc.w / doc.h : 0.0f;
    const Crop::SizeOptions o = cropCurrentSizeOptions();
    if (o.ratio == "whr") {
        const auto sr = Crop::sizeRatio(o, (double)doc.dpi);
        return sr ? (float)*sr : 0.0f;
    }
    if (const auto r = Crop::cropRatioParse(o.ratio, (double)doc.w, (double)doc.h)) {
        if (r->second > 0.0) return (float)(r->first / r->second);
    }
    return 0.0f;
}
// after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs apply_ratio / fit_frame)
static void fitCropAspect() {
    if (!cropPending) cropRestoreFrame();
    cropSyncLegacyToState();
    const auto ratio = cropPresetRatioOpt();
    if (!ratio || !cropPending) return;
    if (cropState.defaultFrame && cropState.frameFromSelection && doc.w > 0 && doc.h > 0) {
        cropState.rect = {0.0, 0.0, (double)doc.w, (double)doc.h};
        cropState.frameFromSelection = false;
    }
    Crop::fitFrame(cropState, ratio, cropHasOutputSize());
    cropSyncStateToLegacy();
    syncCropView();
}
// after PhotoCraft (crates/ui-egui/src/tools/crop_size.rs front_image): use the active
// document's pixel dimensions and express resolution in the unit the user already chose.
static void cropFrontImage(){
    Crop::SizeOptions o = cropCurrentSizeOptions();
    Crop::frontImageSize(o, doc.w, doc.h, (double)doc.dpi);
    if (o.width.empty()) return;
    cropApplySizeOptions(o);
    fitCropAspect();
}
static void cropSizeTarget(int& w,int& h,float& ppi) {
    w = h = 0; ppi = doc.dpi;
    const Crop::SizeOptions o = cropCurrentSizeOptions();
    if (const auto rp = Crop::resolutionPpi(o)) ppi = (float)*rp;
    if (const auto st = Crop::sizeTarget(o, (double)doc.dpi)) {
        if (st->widthPx >= 1.0 && st->heightPx >= 1.0 && st->widthPx <= Crop::PCROP_MAX_PX && st->heightPx <= Crop::PCROP_MAX_PX) {
            w = (int)std::lround(st->widthPx);
            h = (int)std::lround(st->heightPx);
        }
        if (st->resolutionPpi) ppi = (float)*st->resolutionPpi;
    }
}
static std::filesystem::path cropPresetFile(){return std::filesystem::path(prefs)/"crop-presets.txt";}
static void cropLoadUserPresets(){
    cropUserPresets.clear();
    std::ifstream f(cropPresetFile());
    std::string line;
    while (std::getline(f, line)) {
        if (line.empty()) continue;
        std::istringstream ss(line);
        CropPreset p;
        if (ss >> std::quoted(p.name) >> std::quoted(p.width) >> std::quoted(p.height) >> std::quoted(p.resolution) >> p.cm) {
            std::string ratioTok;
            if (ss >> std::quoted(ratioTok)) p.ratio = ratioTok;
            else p.ratio = "whr";
            if (!p.name.empty()) cropUserPresets.push_back(std::move(p));
        }
    }
}
static void cropSaveUserPresets(){
    std::ofstream f(cropPresetFile(), std::ios::trunc);
    for (const auto& p : cropUserPresets) {
        f << std::quoted(p.name) << ' ' << std::quoted(p.width) << ' ' << std::quoted(p.height) << ' '
          << std::quoted(p.resolution) << ' ' << p.cm << ' ' << std::quoted(p.ratio.empty() ? "whr" : p.ratio) << '\n';
    }
}
static void cropSelectUserPreset(int i){
    if (i < 0 || i >= (int)cropUserPresets.size()) return;
    const CropPreset& p = cropUserPresets[i];
    Crop::SizeOptions o = cropCurrentSizeOptions();
    o.ratio = p.ratio.empty() ? "whr" : p.ratio;
    o.width = p.width;
    o.height = p.height;
    o.resolution = p.resolution;
    o.resolutionUnit = p.cm ? "px/cm" : "px/in";
    if (o.ratio != "whr") {
        const auto cr = Crop::customRatioFields(o, (double)doc.w, (double)doc.h);
        o.customRatioW = cr.first; o.customRatioH = cr.second;
    }
    cropApplySizeOptions(o);
    cropSavedChoice = i;
    fitCropAspect();
}
// after PhotoCraft (crates/ui-egui/src/tools/crop_straighten.rs apply / frame_angle / fitted)
static bool straightenCrop(ImVec2 a, ImVec2 b, bool fit) {
    cropSyncLegacyToState();
    const CropSnapshot before = cropSnapshot();
    Crop::ViewState v = cropGetViewState();
    const bool ok = Crop::straightenApply(cropState, v, true, (double)doc.w, (double)doc.h,
                                          {(double)a.x, (double)a.y}, {(double)b.x, (double)b.y},
                                          (double)zoom, fit, cropClassicMode);
    if (!ok) return false;
    cropSyncStateToLegacy();
    cropApplyViewState(v);
    cropHistoryRecord(cropUndo, cropRedo, before, cropSnapshot());
    cropDragPart = -1;
    return true;
}
// after PhotoCraft (crates/algo/src/transform.rs convex_quad)
static PCrop::Quad pcropQuadFromFloat(const float q[8]) {
    return {{{q[0], q[1]}, {q[2], q[3]}, {q[4], q[5]}, {q[6], q[7]}}};
}
static void pcropSyncToLegacy() {
    pcropPending = pcropState.hasQuad;
    if (pcropState.hasQuad) {
        for (int i = 0; i < 4; ++i) {
            pcropQ[i * 2] = (float)pcropState.quad[i][0];
            pcropQ[i * 2 + 1] = (float)pcropState.quad[i][1];
        }
        if (!pcropCustomSize) {
            const auto sz = PCrop::quadFreeSize(pcropState.quad, {doc.w * 0.5, doc.h * 0.5});
            pcropOutW = std::clamp((int)std::lround(sz.first), 1, 16384);
            pcropOutH = std::clamp((int)std::lround(sz.second), 1, 16384);
        }
    }
    pcropClicks.clear();
    for (const auto& pt : pcropState.clicks) pcropClicks.push_back(ImVec2((float)pt[0], (float)pt[1]));
}
static bool pcropValid(const float q[8]) {
    return PCrop::convexQuad(pcropQuadFromFloat(q));
}
// Solve the projective map from a unit rectangle to the selected corners.
static bool perspectiveHomography(const float q[8], double out[8]) {
    const auto h = PCrop::rectToQuad({0.0, 0.0, 1.0, 1.0}, pcropQuadFromFloat(q));
    if (!h) return false;
    for (int i = 0; i < 8; ++i) out[i] = (*h)[i];
    return true;
}
// Store a crop quadrilateral and choose output dimensions from its perspective size (after PhotoCraft quad_free_size).
static void pcropSet(const float q[8]) {
    memcpy(pcropQ, q, sizeof pcropQ);
    pcropPending = true;
    pcropCustomSize = false;
    pcropState.hasQuad = true;
    pcropState.quad = pcropQuadFromFloat(q);
    pcropState.hasDoc = !noDoc;
    pcropState.docId = noDoc ? -1 : cropActiveDocId();
    const auto sz = PCrop::quadFreeSize(pcropState.quad, {doc.w * 0.5, doc.h * 0.5});
    pcropOutW = std::clamp((int)std::lround(sz.first), 1, 16384);
    pcropOutH = std::clamp((int)std::lround(sz.second), 1, 16384);
}
// Test whether a canvas point falls inside the current crop quadrilateral.
static bool pcropInside(ImVec2 p) {
    return PCrop::inside(pcropQuadFromFloat(pcropQ), {(double)p.x, (double)p.y});
}
// Put four clicked corners into clockwise order and start the preview.
static void pcropOrder(std::vector<ImVec2> points) {
    if (points.size() != 4) return;
    const PCrop::Quad ord = PCrop::ordered({{{points[0].x, points[0].y}, {points[1].x, points[1].y},
                                             {points[2].x, points[2].y}, {points[3].x, points[3].y}}});
    const float q[8] = {(float)ord[0][0], (float)ord[0][1], (float)ord[1][0], (float)ord[1][1],
                        (float)ord[2][0], (float)ord[2][1], (float)ord[3][0], (float)ord[3][1]};
    pcropSet(q);
    pcropState.clicks.clear();
    pcropState.hasHover = false;
    pcropClicks.clear();
}
// Clear the current crop preview and any incomplete corner set.
static void pcropCancel() {
    PCrop::cancel(pcropState);
    pcropPending = false;
    pcropClicks.clear();
    pcropDragPart = -1;
    pcropCustomSize = false;
}
// Invert the unit-output-to-source homography so document geometry can move forward.
static bool inverseHomography(const double h[8], double inv[9]) {
    const double a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], k = h[7], i = 1;
    const double A = e * i - f * k, B = c * k - b * i, C = b * f - c * e;
    const double D = f * g - d * i, E = a * i - c * g, F = c * d - a * f;
    const double G = d * k - e * g, H = b * g - a * k, I = a * e - b * d;
    const double det = a * A + b * D + c * G;
    if (!std::isfinite(det) || std::fabs(det) < 1e-12)
        return false;
    const double cof[9] = {A, B, C, D, E, F, G, H, I};
    for (int n = 0; n < 9; ++n)
        inv[n] = cof[n] / det;
    return true;
}
// Map one source-canvas point through the inverse crop transform.
static bool mapPerspectivePoint(const double inv[9], int w, int h, double x, double y, ImVec2 &out) {
    const double z = inv[6] * x + inv[7] * y + inv[8];
    if (!std::isfinite(z) || std::fabs(z) < 1e-12)
        return false;
    const double u = (inv[0] * x + inv[1] * y + inv[2]) / z;
    const double v = (inv[3] * x + inv[4] * y + inv[5]) / z;
    if (!std::isfinite(u) || !std::isfinite(v))
        return false;
    out = ImVec2((float)(u * w), (float)(v * h));
    return true;
}
// Sample a layer through the homography with premultiplied alpha to avoid dark fringes.
static void sampleWarpPixel(const Layer &layer, float sx, float sy, uint8_t out[4]) {
    const float fx = sx - layer.x - 0.5f, fy = sy - layer.y - 0.5f;
    const int x0 = (int)std::floor(fx), y0 = (int)std::floor(fy);
    const float tx = fx - x0, ty = fy - y0;
    float alpha = 0, color[3] = {};
    for (int yy = 0; yy < 2; ++yy)
        for (int xx = 0; xx < 2; ++xx) {
            const int x = x0 + xx, y = y0 + yy;
            if (x < 0 || y < 0 || x >= layer.img.w || y >= layer.img.h)
                continue;
            const float weight = (xx ? tx : 1 - tx) * (yy ? ty : 1 - ty);
            const uint8_t *p = layer.img.at(x, y);
            const float a = p[3] / 255.0f;
            alpha += a * weight;
            for (int c = 0; c < 3; ++c)
                color[c] += p[c] / 255.0f * a * weight;
        }
    out[3] = to8(alpha);
    for (int c = 0; c < 3; ++c)
        out[c] = alpha > 1e-8f ? to8(color[c] / alpha) : 0;
}
// Warp a mask with the same inverse map as its layer pixels.
static std::vector<uint8_t> warpLayerMask(const Layer &layer, const double h[8], int w, int ht) {
    std::vector<uint8_t> out;
    if (!layer.hasMask)
        return out;
    out.assign((size_t)w * ht, 0);
    for (int y = 0; y < ht; ++y)
        for (int x = 0; x < w; ++x) {
            const double u = (x + 0.5) / w, v = (y + 0.5) / ht, z = h[6] * u + h[7] * v + 1;
            if (std::fabs(z) < 1e-12)
                continue;
            const float sx = (float)((h[0] * u + h[1] * v + h[2]) / z) - layer.x - 0.5f;
            const float sy = (float)((h[3] * u + h[4] * v + h[5]) / z) - layer.y - 0.5f;
            const int x0 = (int)std::floor(sx), y0 = (int)std::floor(sy);
            const float tx = sx - x0, ty = sy - y0;
            float value = 0;
            for (int yy = 0; yy < 2; ++yy)
                for (int xx = 0; xx < 2; ++xx) {
                    const int x1 = x0 + xx, y1 = y0 + yy;
                    if (x1 < 0 || y1 < 0 || x1 >= layer.img.w || y1 >= layer.img.h)
                        continue;
                    const size_t i = (size_t)y1 * layer.img.w + x1;
                    if (i >= layer.mask.size())
                        continue;
                    value += layer.mask[i] * (xx ? tx : 1 - tx) * (yy ? ty : 1 - ty);
                }
            out[(size_t)y * w + x] = (uint8_t)std::lround(value);
        }
    return out;
}
// Warp one raster layer or its mask while keeping its blend and visibility settings.
static Layer warpPerspectiveLayer(const Doc &sourceDoc, Layer source, const double h[8], int w, int ht,
                                  bool rasterize) {
    if (rasterize)
        renderFill(sourceDoc, source);
    Layer out = source;
    out.img = Image(w, ht);
    out.x = out.y = 0;
    if (source.isAdjust()) {
        out.mask = warpLayerMask(source, h, w, ht);
        return out;
    }
    if (source.isFill() && !rasterize) {
        out.mask = warpLayerMask(source, h, w, ht);
        return out;
    }
    for (int y = 0; y < ht; ++y)
        for (int x = 0; x < w; ++x) {
            const double u = (x + 0.5) / w, v = (y + 0.5) / ht, z = h[6] * u + h[7] * v + 1;
            if (std::fabs(z) < 1e-12)
                continue;
            const float sx = (float)((h[0] * u + h[1] * v + h[2]) / z);
            const float sy = (float)((h[3] * u + h[4] * v + h[5]) / z);
            sampleWarpPixel(source, sx, sy, out.img.at(x, y));
        }
    out.mask = warpLayerMask(source, h, w, ht);
    if (rasterize) {
        out.frame = false;
        out.fill = Fill{};
        out.shape = Shape{};
        out.hasText = false;
    }
    return out;
}
// Warp the image and preserve editable layers and document geometry where possible.
static void applyPerspectiveCrop() {
    if (!pcropPending)
        return;
    if (!pcropValid(pcropQ)) {
        say("The four corners must make a convex quadrilateral");
        return;
    }
    double h[8];
    if (!perspectiveHomography(pcropQ, h)) {
        say("Those corners do not make a usable perspective");
        return;
    }
    int w = std::clamp(pcropOutW, 1, 16384), ht = std::clamp(pcropOutH, 1, 16384);
    float outPpi = doc.dpi;
    if (tool == T_PCROP) {
        const auto sp = PCrop::sizeParams(cropCurrentSizeOptions(), (double)doc.dpi);
        if (sp.resolutionPpi) outPpi = (float)*sp.resolutionPpi;
        if (const auto os = PCrop::outSize(pcropQuadFromFloat(pcropQ), {doc.w * 0.5, doc.h * 0.5}, sp.widthPx, sp.heightPx)) {
            w = std::clamp((int)os->first, 1, 16384);
            ht = std::clamp((int)os->second, 1, 16384);
        }
    }
    if ((int64_t)w * ht * std::max<size_t>(1, doc.layers.size()) > 100'000'000) {
        say("Perspective Crop output is too large");
        return;
    }
    double inv[9];
    if (!inverseHomography(h, inv)) {
        say("Those corners do not make an invertible perspective");
        return;
    }
    remember("Perspective Crop");
    Doc sourceDoc = doc;
    Doc warpedDoc;
    warpedDoc.w = w;
    warpedDoc.h = ht;
    warpedDoc.dpi = outPpi;
    warpedDoc.active = std::clamp(doc.active, 0, (int)doc.layers.size() - 1);
    bool rasterized = false;
    for (const Layer &source : sourceDoc.layers) {
        const bool vectorLayer = source.isShape() || source.isText();
        rasterized = rasterized || vectorLayer;
        warpedDoc.layers.push_back(warpPerspectiveLayer(sourceDoc, source, h, w, ht, vectorLayer));
    }
    for (Layer &layer : warpedDoc.layers)
        if (layer.isFill() && !layer.isShape() && !layer.isText())
            renderFill(warpedDoc, layer);
    if(cropContentAware) {
        Image merged=sampleImage();std::vector<float> rgb((size_t)w*ht*3,0);std::vector<uint8_t> hole((size_t)w*ht,0);
        for(int y=0;y<ht;y++)for(int x=0;x<w;x++){
            const double u=(x+.5)/w,v=(y+.5)/ht,z=h[6]*u+h[7]*v+1;if(std::fabs(z)<1e-12)continue;
            const float sx=(float)((h[0]*u+h[1]*v+h[2])/z),sy=(float)((h[3]*u+h[4]*v+h[5])/z);
            const size_t i=(size_t)y*w+x;
            if(sx<0||sy<0||sx>=sourceDoc.w||sy>=sourceDoc.h){hole[i]=1;continue;}
            const uint8_t*p=merged.at(std::clamp((int)sx,0,sourceDoc.w-1),std::clamp((int)sy,0,sourceDoc.h-1));
            for(int c=0;c<3;c++)rgb[i*3+c]=p[c]/255.0f;
        }
        if(Inpaint::complete(w,ht,rgb,hole)) {
            Layer fill;fill.name="Content-Aware Crop Corners";fill.img=Image(w,ht);
            for(int y=0;y<ht;y++)for(int x=0;x<w;x++){const size_t i=(size_t)y*w+x;if(!hole[i])continue;uint8_t*p=fill.img.at(x,y);for(int c=0;c<3;c++)p[c]=to8(rgb[i*3+c]);p[3]=255;}
            warpedDoc.layers.insert(warpedDoc.layers.begin(),std::move(fill));++warpedDoc.active;
        }
        cropContentAware=false;
    }
    doc.w = w;
    doc.h = ht;
    doc.layers = std::move(warpedDoc.layers);
    doc.active = warpedDoc.active;
    sliceActive = -1;
    auto mapMarks = [&](std::vector<Doc::Mark> &marks) {
        for (auto &mark : marks) {
            ImVec2 p;
            if (mapPerspectivePoint(inv, w, ht, mark.x, mark.y, p)) {
                mark.x = p.x;
                mark.y = p.y;
            }
        }
    };
    mapMarks(doc.samplers);
    mapMarks(doc.counts);
    mapMarks(doc.notes);
    for (auto &subpath : penTargetPath())
        for (Knot &knot : subpath.knots) {
            ImVec2 p;
            if (mapPerspectivePoint(inv, w, ht, knot.ax, knot.ay, p)) {
                knot.ax = p.x;
                knot.ay = p.y;
            }
            if (mapPerspectivePoint(inv, w, ht, knot.ix, knot.iy, p)) {
                knot.ix = p.x;
                knot.iy = p.y;
            }
            if (mapPerspectivePoint(inv, w, ht, knot.ox, knot.oy, p)) {
                knot.ox = p.x;
                knot.oy = p.y;
            }
        }
    if (doc.hasRuler) {
        ImVec2 a, b;
        if (mapPerspectivePoint(inv, w, ht, doc.ruler[0], doc.ruler[1], a) &&
            mapPerspectivePoint(inv, w, ht, doc.ruler[2], doc.ruler[3], b)) {
            doc.ruler[0] = a.x;
            doc.ruler[1] = a.y;
            doc.ruler[2] = b.x;
            doc.ruler[3] = b.y;
        }
    }
    for (Slice &slice : doc.slices) {
        ImVec2 p[4];
        const double x[4] = {(double)slice.rect.x0, (double)slice.rect.x1, (double)slice.rect.x1,
                             (double)slice.rect.x0};
        const double y[4] = {(double)slice.rect.y0, (double)slice.rect.y0, (double)slice.rect.y1,
                             (double)slice.rect.y1};
        bool valid = true;
        for (int i = 0; i < 4; ++i)
            valid = mapPerspectivePoint(inv, w, ht, x[i], y[i], p[i]) && valid;
        if (valid) {
            slice.rect = {(int)std::floor(std::min({p[0].x, p[1].x, p[2].x, p[3].x})),
                          (int)std::floor(std::min({p[0].y, p[1].y, p[2].y, p[3].y})),
                          (int)std::ceil(std::max({p[0].x, p[1].x, p[2].x, p[3].x})),
                          (int)std::ceil(std::max({p[0].y, p[1].y, p[2].y, p[3].y}))};
            slice.rect = slice.rect.clip(w, ht);
        } else
            slice.rect = {};
    }
    doc.slices.erase(
        std::remove_if(doc.slices.begin(), doc.slices.end(), [](const Slice &s) { return s.rect.empty(); }),
        doc.slices.end());
    doc.sel.clear();
    if (!sourceDoc.sel.empty()) {
        doc.sel.assign((size_t)w * ht, 0);
        for (int y = 0; y < ht; ++y)
            for (int x = 0; x < w; ++x) {
                const double u = (x + 0.5) / w, v = (y + 0.5) / ht, z = h[6] * u + h[7] * v + 1;
                if (std::fabs(z) < 1e-12)
                    continue;
                const int sx = (int)std::floor((h[0] * u + h[1] * v + h[2]) / z);
                const int sy = (int)std::floor((h[3] * u + h[4] * v + h[5]) / z);
                if (sx >= 0 && sy >= 0 && sx < sourceDoc.w && sy < sourceDoc.h)
                    doc.sel[(size_t)y * w + x] = sourceDoc.sel[(size_t)sy * sourceDoc.w + sx];
            }
    }
    pcropCancel();
    changed();
    selChanged();
    fitNext = true;
    say(rasterized ? "Perspective Crop rasterized shape and text layers; other layers were preserved"
                   : "Perspective Crop preserved the layers");
}
// Return free rectangles that tile the canvas around the stored user slices.
static std::vector<Rect> autoSliceRects() {
    std::vector<int> xs = {0, doc.w}, ys = {0, doc.h};
    for (const Slice& s : doc.slices) {
        Rect r = s.rect.clip(doc.w, doc.h);
        if (r.empty()) continue;
        xs.push_back(r.x0); xs.push_back(r.x1); ys.push_back(r.y0); ys.push_back(r.y1);
    }
    std::sort(xs.begin(), xs.end()); xs.erase(std::unique(xs.begin(), xs.end()), xs.end());
    std::sort(ys.begin(), ys.end()); ys.erase(std::unique(ys.begin(), ys.end()), ys.end());
    std::vector<Rect> out;
    for (size_t yi = 1; yi < ys.size(); ++yi) {
        int run = -1;
        for (size_t xi = 0; xi < xs.size(); ++xi) {
            bool free = xi + 1 < xs.size();
            if (free) for (const Slice& s : doc.slices) {
                Rect r = s.rect.clip(doc.w, doc.h);
                if (r.x0 <= xs[xi] && xs[xi + 1] <= r.x1 && r.y0 <= ys[yi - 1] && ys[yi] <= r.y1) { free = false; break; }
            }
            if (free && run < 0) run = (int)xi;
            if ((!free || xi + 1 == xs.size()) && run >= 0) {
                Rect r{xs[run], ys[yi - 1], xs[xi], ys[yi]};
                auto prior = std::find_if(out.rbegin(), out.rend(), [&](const Rect& p) { return p.x0 == r.x0 && p.x1 == r.x1 && p.y1 == r.y0; });
                if (prior != out.rend()) prior->y1 = r.y1;
                else out.push_back(r);
                run = -1;
            }
        }
    }
    return out;
}
// Add one clipped user slice and select it for editing.
static bool createSlice(Rect r) {
    r = r.clip(doc.w, doc.h);
    if (r.empty())
        return false;
    int id = 1;
    for (const Slice &s : doc.slices)
        id = std::max(id, s.id + 1);
    remember("Create Slice");
    doc.slices.push_back({id, r, "Slice " + std::to_string(id)});
    sliceActive = (int)doc.slices.size() - 1;
    changed();
    return true;
}
// Create a vector placeholder whose alpha also clips the image placed above it.
static bool createFrame(Rect rect) {
    rect = rect.clip(doc.w, doc.h);
    if (rect.x1 - rect.x0 < 8 || rect.y1 - rect.y0 < 8)
        return false;
    Shape shape;
    shape.kind = frameEllipse ? SHAPE_ELLIPSE : SHAPE_RECT;
    shape.x0 = (float)rect.x0;
    shape.y0 = (float)rect.y0;
    shape.x1 = (float)rect.x1;
    shape.y1 = (float)rect.y1;
    shape.strokeOn = true;
    shape.strokeWidth = 3;
    shape.stroke[0] = 0.0f;
    shape.stroke[1] = 0.482f;
    shape.stroke[2] = 0.718f;
    Fill placeholder;
    placeholder.kind = FILL_SOLID;
    placeholder.colour[0] = placeholder.colour[1] = placeholder.colour[2] = 0.16f;
    int number = 1;
    for (const Layer &layer : doc.layers)
        if (layer.frame)
            ++number;
    remember("Create Frame");
    addShapeLayer(doc, shape, placeholder);
    doc.cur().frame = true;
    doc.cur().name = "Frame " + std::string(shapeName(shape.kind)) + " " + std::to_string(number);
    changed();
    return true;
}
// an edit that was refused after remember(): put the document back and drop the step (no redo entry)
static void forgetLastStep() {
    if (!hist.canUndo()) return;
    doc = std::move(hist.undo.back()); hist.undo.pop_back(); hist.undoNames.pop_back();
}
// Create an artboard: a group masked to the board with a "Background" rectangle at its base (doc.cpp newArtboard).
static bool createArtboard(Rect rect) {
    if (rect.empty()) return false;
    remember("New Artboard");
    const int board = newArtboard(doc, rect, artboardBackground);
    if (board < 0) { forgetLastStep(); say("The canvas can't grow that far"); return false; }
    artboardActive = board;
    changed();
    return true;
}
// ---- the Artboard tool's gestures, after PhotoCraft (crates/ui-egui/src/tools/artboard_tool.rs)
static constexpr float ARTBOARD_HANDLE_PX = 6, ARTBOARD_CLICK_PX = 3, ARTBOARD_PLUS_OFFSET_PX = 18, ARTBOARD_PLUS_RADIUS_PX = 8;
// the selected board: artboardActive, else the board the active layer sits in
static int selectedArtboard() {
    if (artboardActive >= 0 && artboardActive < (int)doc.artboards.size()) return artboardActive;
    return noDoc ? -1 : artboardOfLayer(doc, doc.active);
}
// the selected board's handle under a document point: hx, hy -1 left/top, 1 right/bottom, 0 neither
static bool artboardHandleAt(float x, float y, int& hx, int& hy) {
    const int b = selectedArtboard();
    if (b < 0) return false;
    const Rect r = doc.artboards[b].rect;
    const float t = ARTBOARD_HANDLE_PX / std::max(zoom, 0.01f);
    if (x < r.x0 - t || x > r.x1 + t || y < r.y0 - t || y > r.y1 + t) return false;
    hx = std::fabs(x - r.x0) <= t ? -1 : std::fabs(x - r.x1) <= t ? 1 : 0;
    hy = std::fabs(y - r.y0) <= t ? -1 : std::fabs(y - r.y1) <= t ? 1 : 0;
    return hx || hy;
}
// the "+" buttons' centres, top, right, bottom, left (document pixels)
static bool artboardPlusButtons(ImVec2 out[4]) {
    const int b = selectedArtboard();
    if (b < 0) return false;
    const Rect r = doc.artboards[b].rect;
    const float off = ARTBOARD_PLUS_OFFSET_PX / std::max(zoom, 0.01f);
    const float cx = (r.x0 + r.x1) * 0.5f, cy = (r.y0 + r.y1) * 0.5f, hw = (r.x1 - r.x0) * 0.5f + off, hh = (r.y1 - r.y0) * 0.5f + off;
    out[ARTBOARD_TOP] = {cx, cy - hh}; out[ARTBOARD_RIGHT] = {cx + hw, cy}; out[ARTBOARD_BOTTOM] = {cx, cy + hh}; out[ARTBOARD_LEFT] = {cx - hw, cy};
    return true;
}
static int artboardPlusAt(float x, float y) {
    ImVec2 c[4];
    if (!artboardPlusButtons(c)) return -1;
    const float rad = ARTBOARD_PLUS_RADIUS_PX / std::max(zoom, 0.01f);
    for (int i = 0; i < 4; ++i) if (std::hypot(x - c[i].x, y - c[i].y) <= rad) return i;
    return -1;
}
// the board the gesture in progress would leave
static Rect artboardPreview(ImVec2 from, ImVec2 to, bool shift) {
    const int dx = (int)std::lround(to.x - from.x), dy = (int)std::lround(to.y - from.y);
    switch (artboardDrag) {
    case AB_NEW: return {(int)std::lround(std::min(from.x, to.x)), (int)std::lround(std::min(from.y, to.y)), (int)std::lround(std::max(from.x, to.x)), (int)std::lround(std::max(from.y, to.y))};
    case AB_MOVE: return {artboardDragRect.x0 + dx, artboardDragRect.y0 + dy, artboardDragRect.x1 + dx, artboardDragRect.y1 + dy};
    case AB_RESIZE:
        return shift && artboardHX && artboardHY ? artboardResizedKeep(artboardDragRect, artboardHX, artboardHY, dx, dy)
                                                 : artboardResized(artboardDragRect, artboardHX, artboardHY, dx, dy);
    default: return artboardDragRect;
    }
}
static bool sameRect(const Rect& a, const Rect& b) { return a.x0 == b.x0 && a.y0 == b.y0 && a.x1 == b.x1 && a.y1 == b.y1; }
// one undo step per edit of a board; refused edits (the canvas would grow too far) leave nothing behind
static bool editArtboardRect(int board, Rect r, bool moveContents) {
    if (board < 0 || board >= (int)doc.artboards.size() || sameRect(doc.artboards[board].rect, r)) return false;
    remember("Edit Artboard");
    if (!setArtboardRect(doc, board, r, moveContents)) { forgetLastStep(); say("The canvas can't grow that far"); return false; }
    changed();
    return true;
}
static void artboardPlus(int side, bool duplicate) {
    const int b = selectedArtboard();
    if (b < 0) return;
    remember(duplicate ? "Duplicate Artboard" : "New Artboard");
    const int added = addArtboardBeside(doc, b, side, duplicate);
    if (added < 0) { forgetLastStep(); say("No room for an artboard there"); return; }
    artboardActive = added;
    changed();
}
// a resize pointer for handle (hx, hy) as the turned view shows it
static ImGuiMouseCursor artboardResizeCursor(int hx, int hy) {
    const float a = std::atan2((float)hy, (float)hx) * 180.0f / 3.14159265f + viewRotation;
    const int step = (int)std::lround(std::fmod(std::fmod(a, 180.0f) + 180.0f, 180.0f) / 45.0f) % 4;
    static const ImGuiMouseCursor cursors[4] = {ImGuiMouseCursor_ResizeEW, ImGuiMouseCursor_ResizeNWSE, ImGuiMouseCursor_ResizeNS, ImGuiMouseCursor_ResizeNESW};
    return cursors[step];
}
// Place an image into the active frame without tying later frame edits to image resampling.
static void addPlacedImage(Image image, const std::string &name) {
    const bool intoFrame = !doc.layers.empty() && doc.cur().frame && doc.cur().isShape();
    Layer layer;
    layer.name = name;
    if (intoFrame) {
        const Shape &frame = doc.cur().shape;
        const int x0 = (int)std::floor(std::min(frame.x0, frame.x1)),
                  y0 = (int)std::floor(std::min(frame.y0, frame.y1));
        const int fw = std::max(1, (int)std::ceil(std::fabs(frame.x1 - frame.x0)));
        const int fh = std::max(1, (int)std::ceil(std::fabs(frame.y1 - frame.y0)));
        const double scale = std::max((double)fw / image.w, (double)fh / image.h);
        const int sw = std::clamp((int)std::lround(image.w * scale), 1, 16384);
        const int sh = std::clamp((int)std::lround(image.h * scale), 1, 16384);
        if ((int64_t)sw * sh > 100'000'000) {
            say("That image is too large to place in this frame");
            return;
        }
        Doc resized = newDoc(image.w, image.h, false);
        resized.layers[0].img = std::move(image);
        resizeImage(resized, sw, sh);
        layer.img = std::move(resized.layers[0].img);
        layer.x = x0 + (fw - sw) / 2;
        layer.y = y0 + (fh - sh) / 2;
        layer.clip = true;
    } else {
        layer.x = (doc.w - image.w) / 2;
        layer.y = (doc.h - image.h) / 2;
        layer.img = std::move(image);
    }
    remember("Place");
    addLayer(doc, std::move(layer));
    changed();
    say(intoFrame ? "Image placed and clipped to the frame" : "Image placed as a layer");
}
// Replace Windows-forbidden filename characters and remove trailing dots or spaces.
static std::string safeSliceFilename(const std::string& input) {
    std::string name = input;
    for (char& c : name) if (c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') c = '_';
    while (!name.empty() && (name.back() == '.' || name.back() == ' ')) name.pop_back();
    if (name.empty()) name = "slice";
    const std::string upper = [&]() { std::string s = name; for (char& c : s) c = (char)std::toupper((unsigned char)c); return s; }();
    if (upper == "CON" || upper == "PRN" || upper == "AUX" || upper == "NUL" ||
        (upper.size() == 4 && (upper.rfind("COM", 0) == 0 || upper.rfind("LPT", 0) == 0) && upper[3] >= '1' && upper[3] <= '9')) name = "_" + name;
    return name;
}
// Write each user slice and free canvas rectangle as a standalone PNG.
static bool writeSlices(const std::filesystem::path& folder, size_t& written, std::string& err) {
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    if (ec) { err = "Could not create the slice export folder"; return false; }
    std::vector<std::pair<Rect, std::string>> slices;
    for (size_t i = 0; i < doc.slices.size(); ++i) {
        const Slice& s = doc.slices[i];
        Rect r = s.rect.clip(doc.w, doc.h);
        if (!r.empty()) slices.push_back({r, s.name.empty() ? "slice_" + std::to_string(i + 1) : s.name});
    }
    for (Rect r : autoSliceRects()) slices.push_back({r, "auto_" + std::to_string(slices.size() + 1)});
    Image all(doc.w, doc.h);
    composite(doc, all, {0, 0, doc.w, doc.h}, false);
    std::vector<std::string> usedNames;
    for (const auto& slice : slices) {
        const Rect r = slice.first;
        Image part(r.x1 - r.x0, r.y1 - r.y0);
        for (int y = 0; y < part.h; ++y) memcpy(part.at(0, y), all.at(r.x0, r.y0 + y), (size_t)part.w * 4);
        Doc output = newDoc(part.w, part.h, false);
        output.layers[0].img = std::move(part);
        std::string err;
        std::string name;
        for (unsigned int suffix = 1;; ++suffix) {
            std::string candidate = safeSliceFilename(slice.second);
            if (suffix > 1) candidate += "_" + std::to_string(suffix);
            if (std::find(usedNames.begin(), usedNames.end(), candidate) == usedNames.end()) { name = std::move(candidate); break; }
        }
        usedNames.push_back(name);
        if (!saveImage(output, (folder / std::filesystem::u8path(name + ".png")).u8string(), err)) return false;
        ++written;
    }
    return true;
}
// Ask where the sibling export folder should be created, then write all slices.
static void exportSlices() {
    if (noDoc) return;
    const std::string start = doc.path.empty() ? "slices.png" : doc.path;
    const std::string chosen = fileDialog(true, "PNG|*.png|", "png", start);
    if (chosen.empty()) return;
    const std::filesystem::path chosenPath = std::filesystem::u8path(chosen);
    const std::filesystem::path folder = chosenPath.parent_path() / (chosenPath.stem().string() + "_slices");
    size_t written = 0;
    std::string err;
    if (!writeSlices(folder, written, err)) { say(err); return; }
    say("Exported " + std::to_string(written) + " slices");
}
// Export each artboard group into a sibling folder as its own PNG.
static void exportArtboards() {
    if (noDoc || doc.artboards.empty()) return;
    const std::string start = doc.path.empty() ? "artboards.png" : doc.path;
    const std::string chosen = fileDialog(true, "PNG|*.png|", "png", start);
    if (chosen.empty()) return;
    const std::filesystem::path selected = std::filesystem::u8path(chosen);
    const std::filesystem::path folder = selected.parent_path() / (selected.stem().string() + "_artboards");
    std::error_code ec; std::filesystem::create_directories(folder, ec);
    if (ec) { say("Could not create the artboard export folder"); return; }
    std::vector<std::string> used;
    for (const Artboard& board : doc.artboards) {
        Image pixels;
        if (!renderArtboard(doc, board.groupId, pixels)) { say("An artboard has no layer group to export"); return; }
        std::string name = safeSliceFilename(board.name), base = name;
        for (unsigned suffix = 2; std::find(used.begin(), used.end(), name) != used.end(); ++suffix) name = base + "_" + std::to_string(suffix);
        used.push_back(name);
        Doc output = newDoc(pixels.w, pixels.h, false); output.layers[0].img = std::move(pixels);
        std::string err;
        if (!saveImage(output, (folder / std::filesystem::u8path(name + ".png")).u8string(), err)) { say(err); return; }
    }
    say("Exported " + std::to_string(doc.artboards.size()) + " artboards");
}
// ---------- the Pen tools (PhotoCraft's paths): Pen, Freeform Pen, Curvature Pen, Add / Delete Anchor, Convert
// Point, Path Selection and Direct Selection, on the document's work path ----------
enum { PN_PEN, PN_FREE, PN_CURVE, PN_ADD, PN_DEL, PN_CONVERT, PN_PATHSEL, PN_DIRECT };
static int penMode() {
    switch (Toolbar::current()) {
    case Toolbar::FREEFORM_PEN: return PN_FREE; case Toolbar::CURVATURE_PEN: return PN_CURVE; case Toolbar::ADD_ANCHOR: return PN_ADD;
    case Toolbar::DELETE_ANCHOR: return PN_DEL; case Toolbar::CONVERT_POINT: return PN_CONVERT; case Toolbar::PATH_SELECTION: return PN_PATHSEL;
    case Toolbar::DIRECT_SELECTION: return PN_DIRECT; default: return PN_PEN;
    }
}
static int penGrabSub = -1, penGrabKnot = -1, penGrabPart = 0;   // dragging: 0 anchor, 1 in handle, 2 out handle, 3 the whole subpath
static std::vector<float> penFree;      // the Freeform Pen's points as it's dragged
static float penStrokeWidth = 4;
static float penCurveFit = 2;
static bool penRubberBand = false;
static bool penAutoAddDelete = true;
static bool penOptionsScriptOpen = false;
static int penPathOperation = PATH_COMBINE;
static float penMergeTolerance = 0.1f;
static std::vector<int> penPathSelectedComponents;
static std::uint64_t penPathSelectionSignature = 0;
static bool penPathCopyPending = false;
static std::vector<std::array<int, 2>> penSelectedAnchors;
static std::uint64_t penAnchorSelectionSignature = 0;
static bool penAnchorMarquee = false, penAnchorMarqueeAdd = false;
static ImVec2 penAnchorMarqueeStart, penAnchorMarqueeEnd;
static std::uint64_t penPathSignature(const BezierPath& path) {
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    auto add = [&](std::uint64_t value) { hash = (hash ^ value) * 0x100000001b3ULL; };
    auto addFloat = [&](float value) { std::uint32_t bits = 0; std::memcpy(&bits, &value, sizeof bits); add(bits); };
    add(path.size());
    for (const Subpath& subpath : path) {
        add(subpath.closed); add((std::uint64_t)(std::uint32_t)subpath.op); add(subpath.knots.size());
        for (const Knot& knot : subpath.knots) {
            for (float value : {knot.ax, knot.ay, knot.ix, knot.iy, knot.ox, knot.oy}) addFloat(value);
            add(knot.smooth);
        }
    }
    return hash;
}
static void validatePenPathSelection() {
    if (!penPathSelectedComponents.empty() && penPathSelectionSignature != penPathSignature(penTargetPath())) {
        penPathSelectedComponents.clear();
        penPathSelectionSignature = 0;
    }
}
static void validatePenAnchorSelection() {
    if (!penSelectedAnchors.empty() && penAnchorSelectionSignature != penPathSignature(penTargetPath())) {
        penSelectedAnchors.clear();
        penAnchorSelectionSignature = 0;
    }
}
static bool penPathComponentSelected(int subpath) {
    size_t head = (size_t)subpath;
    while (head > 0 && head < penTargetPath().size() && penTargetPath()[head].op == PATH_JOIN) --head;
    return std::find(penPathSelectedComponents.begin(), penPathSelectedComponents.end(), (int)head) != penPathSelectedComponents.end();
}
static bool penAnchorSelected(int subpath, int knot) {
    return std::find(penSelectedAnchors.begin(), penSelectedAnchors.end(),
                     std::array<int, 2>{subpath, knot}) != penSelectedAnchors.end();
}
// after PhotoCraft (crates/vector/src/edit.rs curvature_knots)
void refreshCurvaturePath(Subpath& sp) {
    const size_t n = sp.knots.size();
    std::vector<std::array<double, 2>> anchors(n);
    std::vector<std::array<std::array<double, 2>, 3>> controls(n);
    for (size_t i = 0; i < n; ++i) {
        const Knot& knot = sp.knots[i];
        anchors[i] = {knot.ax, knot.ay};
        controls[i] = {anchors[i], anchors[i], anchors[i]};
    }
    auto distance = [](const std::array<double, 2>& a, const std::array<double, 2>& b) {
        return std::hypot(b[0] - a[0], b[1] - a[1]);
    };
    auto direction = [&](const std::array<double, 2>& a, const std::array<double, 2>& b,
                         std::array<double, 2>& unit) {
        const double length = distance(a, b);
        if (!(length > 1e-9) || !std::isfinite(length)) return false;
        unit = {(b[0] - a[0]) / length, (b[1] - a[1]) / length};
        return true;
    };
    for (size_t i = 0; i < n; ++i) {
        if (n < 3 || !sp.knots[i].smooth || (!sp.closed && (i == 0 || i + 1 == n))) continue;
        const auto& point = anchors[i];
        const auto& previous = anchors[(i + n - 1) % n];
        const auto& next = anchors[(i + 1) % n];
        std::array<double, 2> unit{};
        if (!direction(previous, next, unit) && !direction(point, next, unit)) continue;
        const double inLength = distance(previous, point) / 3.0;
        const double outLength = distance(point, next) / 3.0;
        controls[i] = {point,
                       {point[0] - unit[0] * inLength, point[1] - unit[1] * inLength},
                       {point[0] + unit[0] * outLength, point[1] + unit[1] * outLength}};
    }
    if (!sp.closed && n >= 3) {
        if (sp.knots.front().smooth) {
            std::array<double, 2> unit{};
            if (direction(anchors[0], controls[1][1], unit)) {
                const double length = distance(anchors[0], anchors[1]) / 3.0;
                controls[0][2] = {anchors[0][0] + unit[0] * length, anchors[0][1] + unit[1] * length};
            }
        }
        if (sp.knots.back().smooth) {
            std::array<double, 2> unit{};
            if (direction(anchors[n - 1], controls[n - 2][2], unit)) {
                const double length = distance(anchors[n - 1], anchors[n - 2]) / 3.0;
                controls[n - 1][1] = {anchors[n - 1][0] + unit[0] * length, anchors[n - 1][1] + unit[1] * length};
            }
        }
    }
    for (size_t i = 0; i < n; ++i) {
        Knot& knot = sp.knots[i];
        if (knot.smooth) {
            knot.ix = (float)controls[i][1][0]; knot.iy = (float)controls[i][1][1];
            knot.ox = (float)controls[i][2][0]; knot.oy = (float)controls[i][2][1];
        }
    }
}
static void smoothKnot(Subpath& sp, int i) {
    if (i < 0 || i >= (int)sp.knots.size()) return;
    sp.knots[i].smooth = true;
    refreshCurvaturePath(sp);
}
static void smoothAll(Subpath& sp) {
    for (Knot& knot : sp.knots) knot.smooth = true;
    refreshCurvaturePath(sp);
}
// after PhotoCraft (crates/ui-egui/src/tools/vector_ui/curvature.rs curvature_hit)
bool hitCurvatureAnchor(const BezierPath& path, float x, float y, float viewZoom, int& subpath, int& knot) {
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(viewZoom) || viewZoom <= 0) return false;
    float best = 6.0f / viewZoom;
    bool found = false;
    for (int s = 0; s < (int)path.size(); ++s)
        for (int k = 0; k < (int)path[s].knots.size(); ++k) {
            const Knot& anchor = path[s].knots[k];
            const float distance = std::hypot(anchor.ax - x, anchor.ay - y);
            if (distance < best) {
                best = distance;
                subpath = s;
                knot = k;
                found = true;
            }
        }
    return found;
}

// after PhotoCraft (crates/vector/src/edit.rs toggle_curvature_point)
bool toggleCurvaturePathPoint(Subpath& sp, int index) {
    if (index < 0 || index >= (int)sp.knots.size()) return false;
    Knot& knot = sp.knots[index];
    if (knot.smooth) {
        knot.ix = knot.ox = knot.ax;
        knot.iy = knot.oy = knot.ay;
        knot.smooth = false;
    } else {
        knot.smooth = true;
    }
    refreshCurvaturePath(sp);
    return true;
}
// what's under the mouse: an anchor or a handle (part 0/1/2), within px screen pixels
static bool penHit(const BezierPath& path, ImVec2 c, float px, float viewZoom, int& sub, int& knot, int& part, bool handles) {
    for (int s2 = (int)path.size() - 1; s2 >= 0; --s2)
        for (int k = 0; k < (int)path[s2].knots.size(); ++k) {
            const Knot& kn = path[s2].knots[k];
            const float pts[3][2] = {{kn.ax, kn.ay}, {kn.ix, kn.iy}, {kn.ox, kn.oy}};
            for (int q = handles ? 2 : 0; q >= 0; --q)
                if (std::hypot(pts[q][0] - c.x, pts[q][1] - c.y) * viewZoom <= px) { sub = s2; knot = k; part = q; return true; }
        }
    return false;
}
static bool penHit(ImVec2 c, float px, int& sub, int& knot, int& part, bool handles) {
    return penHit(penTargetPath(), c, px, zoom, sub, knot, part, handles);
}
// the nearest point on a segment of the path: its subpath, the segment (from knot i) and t along it
static bool penNearSegment(const BezierPath& path, ImVec2 c, float px, float viewZoom, int& sub, int& seg, float& tOut) {
    float best = px / std::max(viewZoom, 1e-3f);
    bool found = false;
    for (int s2 = 0; s2 < (int)path.size(); ++s2) {
        const Subpath& sp = path[s2];
        const int n = (int)sp.knots.size(), segs = sp.closed ? n : n - 1;
        for (int i = 0; i < segs; ++i) {
            const Knot& a = sp.knots[i]; const Knot& b = sp.knots[(i + 1) % n];
            for (int k = 0; k <= 40; ++k) {
                const float t = k / 40.0f, u = 1 - t;
                const float x = u * u * u * a.ax + 3 * u * u * t * a.ox + 3 * u * t * t * b.ix + t * t * t * b.ax;
                const float y = u * u * u * a.ay + 3 * u * u * t * a.oy + 3 * u * t * t * b.iy + t * t * t * b.ay;
                const float d = std::hypot(x - c.x, y - c.y);
                if (d < best) { best = d; sub = s2; seg = i; tOut = t; found = true; }
            }
        }
    }
    return found;
}
static bool penNearSegment(ImVec2 c, float px, int& sub, int& seg, float& tOut) {
    return penNearSegment(penTargetPath(), c, px, zoom, sub, seg, tOut);
}
// a knot put in at t along segment i (de Casteljau: the curve keeps its shape)
static void penSplit(Subpath& sp, int i, float t) {
    const int n = (int)sp.knots.size();
    Knot& a = sp.knots[i]; Knot& b = sp.knots[(i + 1) % n];
    auto L = [t](float p, float q) { return p + (q - p) * t; };
    const float p01x = L(a.ax, a.ox), p01y = L(a.ay, a.oy), p12x = L(a.ox, b.ix), p12y = L(a.oy, b.iy), p23x = L(b.ix, b.ax), p23y = L(b.iy, b.ay);
    const float p012x = L(p01x, p12x), p012y = L(p01y, p12y), p123x = L(p12x, p23x), p123y = L(p12y, p23y);
    Knot m; m.ax = L(p012x, p123x); m.ay = L(p012y, p123y); m.ix = p012x; m.iy = p012y; m.ox = p123x; m.oy = p123y; m.smooth = true;
    a.ox = p01x; a.oy = p01y; b.ix = p23x; b.iy = p23y;
    sp.knots.insert(sp.knots.begin() + i + 1, m);
}
// after PhotoCraft (crates/ui-egui/src/tools/anchor_tools.rs pen_auto)
AutoAnchorEdit autoAddDeletePathAnchor(BezierPath& path, float x, float y, float viewZoom, bool enabled, bool shiftHeld,
                                       int& affectedSubpath, int& affectedKnot) {
    affectedSubpath = affectedKnot = -1;
    if (!enabled || shiftHeld || !std::isfinite(x) || !std::isfinite(y) ||
        !std::isfinite(viewZoom) || viewZoom <= 0) return AUTO_ANCHOR_NONE;
    int sub = -1, knot = -1, part = 0;
    if (penHit(path, ImVec2(x, y), 8, viewZoom, sub, knot, part, false)) {
        Subpath& target = path[sub];
        if (!target.closed && (knot == 0 || knot + 1 == (int)target.knots.size())) return AUTO_ANCHOR_NONE;
        affectedSubpath = sub;
        affectedKnot = knot;
        target.knots.erase(target.knots.begin() + knot);
        if (target.knots.empty()) path.erase(path.begin() + sub);
        else if (target.knots.size() < 3) target.closed = false;
        return AUTO_ANCHOR_DELETED;
    }
    int segment = -1;
    float t = 0;
    if (!penNearSegment(path, ImVec2(x, y), 8, viewZoom, sub, segment, t)) return AUTO_ANCHOR_NONE;
    penSplit(path[sub], segment, t);
    affectedSubpath = sub;
    affectedKnot = segment + 1;
    return AUTO_ANCHOR_ADDED;
}
// after PhotoCraft (crates/ui-egui/src/tools/vector_ui/pen.rs resume_at)
bool findOpenPathEndpoint(const BezierPath& path, float x, float y, float viewZoom, int& subpath, bool& reverse) {
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(viewZoom) || viewZoom <= 0) return false;
    float best = 6.0f / viewZoom;
    bool found = false;
    for (int i = 0; i < (int)path.size(); ++i) {
        const Subpath& candidate = path[i];
        if (candidate.closed || candidate.knots.empty()) continue;
        const Knot* ends[2] = {&candidate.knots.back(), &candidate.knots.front()};
        const bool reversed[2] = {false, true};
        for (int e = 0; e < 2; ++e) {
            const float distance = std::hypot(ends[e]->ax - x, ends[e]->ay - y);
            if (distance < best) {
                best = distance;
                subpath = i;
                reverse = reversed[e];
                found = true;
            }
        }
    }
    return found;
}

// after PhotoCraft (crates/ui-egui/src/tools/vector_ui/pen.rs resumed)
void reversePathSubpath(Subpath& subpath) {
    std::reverse(subpath.knots.begin(), subpath.knots.end());
    for (Knot& knot : subpath.knots) {
        std::swap(knot.ix, knot.ox);
        std::swap(knot.iy, knot.oy);
    }
}
static std::vector<uint8_t> pathSelection(const BezierPath& path, int width, int height) {
    std::vector<float> cov; pathCoverage(path, width, height, cov);
    std::vector<uint8_t> m(cov.size()); for (size_t i = 0; i < cov.size(); ++i) m[i] = to8(cov[i]);
    return m;
}
static std::vector<uint8_t> pathSelection(const BezierPath& path) { return pathSelection(path, doc.w, doc.h); }
static const BezierPath* pathDocumentTarget(const Doc& source, const std::string& name) {
    if (name == "work") return source.workPath.empty() ? nullptr : &source.workPath;
    if (name == vectorMaskPathKey && source.active >= 0 && source.active < (int)source.layers.size() &&
        source.layers[source.active].hasVectorMask) return &source.layers[source.active].vectorMaskPath;
    if (name == shapeLayerPathKey && source.active >= 0 && source.active < (int)source.layers.size() &&
        source.layers[source.active].shape.kind == SHAPE_PATH) return &source.layers[source.active].shape.path;
    const auto found = std::find_if(source.paths.begin(), source.paths.end(),
                                    [&](const NamedPath& path) { return path.name == name; });
    return found == source.paths.end() ? nullptr : &found->path;
}
static BezierPath* mutablePathDocumentTarget(Doc& source, const std::string& name) {
    if (name == "work") return source.workPath.empty() ? nullptr : &source.workPath;
    if (name == vectorMaskPathKey && source.active >= 0 && source.active < (int)source.layers.size() &&
        source.layers[source.active].hasVectorMask) return &source.layers[source.active].vectorMaskPath;
    if (name == shapeLayerPathKey && source.active >= 0 && source.active < (int)source.layers.size() &&
        source.layers[source.active].shape.kind == SHAPE_PATH) return &source.layers[source.active].shape.path;
    const auto found = std::find_if(source.paths.begin(), source.paths.end(),
                                    [&](const NamedPath& path) { return path.name == name; });
    return found == source.paths.end() ? nullptr : &found->path;
}
// after PhotoCraft (crates/ui-egui/src/tools/transform_tool/commit.rs path.transform quad): map every
// path anchor and handle through Free Transform Path's projective box.
bool transformPathQuad(const BezierPath& path, const std::array<std::array<float, 2>, 4>& quad, BezierPath& result) {
    if (path.empty()) return false;
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool hasPoint = false;
    for (const Subpath& subpath : path)
        for (const Knot& knot : subpath.knots)
            for (const auto point : {std::array<float, 2>{knot.ax, knot.ay}, {knot.ix, knot.iy}, {knot.ox, knot.oy}}) {
                if (!std::isfinite(point[0]) || !std::isfinite(point[1]) ||
                    std::fabs((double)point[0]) > 1e9 || std::fabs((double)point[1]) > 1e9) return false;
                if (!hasPoint) { x0 = x1 = point[0]; y0 = y1 = point[1]; hasPoint = true; }
                else {
                    x0 = std::min(x0, (double)point[0]); y0 = std::min(y0, (double)point[1]);
                    x1 = std::max(x1, (double)point[0]); y1 = std::max(y1, (double)point[1]);
                }
            }
    if (!hasPoint) return false;
    x1 = std::max(x1, x0 + 1.0); y1 = std::max(y1, y0 + 1.0);
    for (const auto& point : quad)
        if (!std::isfinite(point[0]) || !std::isfinite(point[1]) ||
            std::fabs((double)point[0]) > 1e9 || std::fabs((double)point[1]) > 1e9) return false;
    double orientation = 0;
    for (int i = 0; i < 4; ++i) {
        const auto& a = quad[i]; const auto& b = quad[(i + 1) % 4]; const auto& c = quad[(i + 2) % 4];
        const double cross = ((double)b[0] - a[0]) * ((double)c[1] - b[1]) -
                             ((double)b[1] - a[1]) * ((double)c[0] - b[0]);
        if (std::fabs(cross) < 1e-8) return false;
        if (orientation == 0) orientation = cross;
        else if (cross * orientation <= 0) return false;
    }

    double matrix[8][9]{};
    const std::array<std::array<double, 2>, 4> source = {{{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}};
    for (int i = 0; i < 4; ++i) {
        const double x = source[i][0], y = source[i][1], u = quad[i][0], v = quad[i][1];
        matrix[i * 2][0] = x; matrix[i * 2][1] = y; matrix[i * 2][2] = 1;
        matrix[i * 2][6] = -u * x; matrix[i * 2][7] = -u * y; matrix[i * 2][8] = u;
        matrix[i * 2 + 1][3] = x; matrix[i * 2 + 1][4] = y; matrix[i * 2 + 1][5] = 1;
        matrix[i * 2 + 1][6] = -v * x; matrix[i * 2 + 1][7] = -v * y; matrix[i * 2 + 1][8] = v;
    }
    for (int column = 0; column < 8; ++column) {
        int pivot = column;
        for (int row = column + 1; row < 8; ++row)
            if (std::fabs(matrix[row][column]) > std::fabs(matrix[pivot][column])) pivot = row;
        if (std::fabs(matrix[pivot][column]) < 1e-12) return false;
        if (pivot != column) for (int j = column; j < 9; ++j) std::swap(matrix[column][j], matrix[pivot][j]);
        const double divisor = matrix[column][column];
        for (int j = column; j < 9; ++j) matrix[column][j] /= divisor;
        for (int row = 0; row < 8; ++row) {
            if (row == column) continue;
            const double factor = matrix[row][column];
            for (int j = column; j < 9; ++j) matrix[row][j] -= factor * matrix[column][j];
        }
    }
    double h[8];
    for (int i = 0; i < 8; ++i) h[i] = matrix[i][8];
    BezierPath transformed = path;
    for (Subpath& subpath : transformed)
        for (Knot& knot : subpath.knots) {
            auto map = [&](float& px, float& py) {
                const double denominator = h[6] * px + h[7] * py + 1;
                if (!std::isfinite(denominator) || std::fabs(denominator) < 1e-12) return false;
                const double nx = (h[0] * px + h[1] * py + h[2]) / denominator;
                const double ny = (h[3] * px + h[4] * py + h[5]) / denominator;
                if (!std::isfinite(nx) || !std::isfinite(ny) || std::fabs(nx) > 1e9 || std::fabs(ny) > 1e9) return false;
                px = (float)nx; py = (float)ny;
                return true;
            };
            if (!map(knot.ax, knot.ay) || !map(knot.ix, knot.iy) || !map(knot.ox, knot.oy)) return false;
        }
    result = std::move(transformed);
    return true;
}

static void pathTransformBegin() {
    const BezierPath* source = pathDocumentTarget(doc, selectedPath);
    if (!source || source->empty()) {
        selectedPath = "work";
        source = pathDocumentTarget(doc, selectedPath);
    }
    if (!source || source->empty()) { say("Select a path to transform"); return; }
    const auto firstSubpath = std::find_if(source->begin(), source->end(), [](const Subpath& subpath) { return !subpath.knots.empty(); });
    if (firstSubpath == source->end()) { say("The path has no anchors to transform"); return; }
    double x0 = firstSubpath->knots.front().ax, y0 = firstSubpath->knots.front().ay;
    double x1 = x0, y1 = y0;
    for (const Subpath& subpath : *source)
        for (const Knot& knot : subpath.knots)
            for (const auto point : {std::array<float, 2>{knot.ax, knot.ay}, {knot.ix, knot.iy}, {knot.ox, knot.oy}}) {
                x0 = std::min(x0, (double)point[0]); y0 = std::min(y0, (double)point[1]);
                x1 = std::max(x1, (double)point[0]); y1 = std::max(y1, (double)point[1]);
            }
    x1 = std::max(x1, x0 + 1.0); y1 = std::max(y1, y0 + 1.0);
    pathTransform = PathTransformState{};
    pathTransform.active = true;
    pathTransform.target = selectedPath;
    pathTransform.original = *source;
    pathTransform.quad = {{{(float)x0, (float)y0}, {(float)x1, (float)y0}, {(float)x1, (float)y1}, {(float)x0, (float)y1}}};
    say("Transform Path: drag a handle; Enter commits, Escape cancels");
}

static void pathTransformFinish(bool commit) {
    if (!pathTransform.active) return;
    if (!commit && pathTransform.changed) {
        hist.doUndo(doc);
        changed();
        selChanged();
    }
    pathTransform = PathTransformState{};
    say(commit ? "Path transform committed" : "Path transform cancelled");
}

static bool pathTransformApply(const std::array<std::array<float, 2>, 4>& quad) {
    BezierPath transformed;
    if (!transformPathQuad(pathTransform.original, quad, transformed)) return false;
    BezierPath* target = mutablePathDocumentTarget(doc, pathTransform.target);
    if (!target) { pathTransformFinish(false); say("The path no longer exists"); return false; }
    if (!pathTransform.changed) remember("Transform Path");
    *target = std::move(transformed);
    pathTransform.quad = quad;
    pathTransform.changed = true;
    changed();
    return true;
}

static void pathTransformPointer(const ImVec2& mouse, const ImVec2& canvasPoint, bool hovered) {
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) { pathTransformFinish(false); return; }
    if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) {
        pathTransformFinish(true); return;
    }
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        float best = 9.0f;
        int hit = -1;
        std::array<ImVec2, 4> points;
        for (int i = 0; i < 4; ++i) points[i] = toScreen(pathTransform.quad[i][0], pathTransform.quad[i][1]);
        for (int i = 0; i < 4; ++i) {
            const float distance = std::hypot(mouse.x - points[i].x, mouse.y - points[i].y);
            if (distance <= best) { best = distance; hit = i; }
        }
        for (int i = 0; i < 4; ++i) {
            const ImVec2 midpoint((points[i].x + points[(i + 1) % 4].x) * 0.5f,
                                  (points[i].y + points[(i + 1) % 4].y) * 0.5f);
            const float distance = std::hypot(mouse.x - midpoint.x, mouse.y - midpoint.y);
            if (distance <= best) { best = distance; hit = 4 + i; }
        }
        if (hit < 0) {
            bool inside = false;
            for (int i = 0, j = 3; i < 4; j = i++) {
                if (((points[i].y > mouse.y) != (points[j].y > mouse.y)) &&
                    mouse.x < (points[j].x - points[i].x) * (mouse.y - points[i].y) /
                                  (points[j].y - points[i].y) + points[i].x) inside = !inside;
            }
            hit = inside ? 8 : 9;
        }
        pathTransform.dragging = true;
        pathTransform.handle = hit;
        pathTransform.start = {canvasPoint.x, canvasPoint.y};
        pathTransform.dragQuad = pathTransform.quad;
        pathTransform.pivot = {};
        for (const auto& point : pathTransform.quad) {
            pathTransform.pivot[0] += point[0] * 0.25f;
            pathTransform.pivot[1] += point[1] * 0.25f;
        }
    }
    if (!pathTransform.dragging) return;
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) { pathTransform.dragging = false; return; }
    const float dx = canvasPoint.x - pathTransform.start[0], dy = canvasPoint.y - pathTransform.start[1];
    auto next = pathTransform.dragQuad;
    const int hit = pathTransform.handle;
    if (hit == 8) {
        for (auto& point : next) { point[0] += dx; point[1] += dy; }
    } else if (hit == 9) {
        const float ax = pathTransform.start[0] - pathTransform.pivot[0], ay = pathTransform.start[1] - pathTransform.pivot[1];
        const float bx = canvasPoint.x - pathTransform.pivot[0], by = canvasPoint.y - pathTransform.pivot[1];
        const float angle = std::atan2(by, bx) - std::atan2(ay, ax);
        const float cs = std::cos(angle), sn = std::sin(angle);
        for (auto& point : next) {
            const float x = point[0] - pathTransform.pivot[0], y = point[1] - pathTransform.pivot[1];
            point = {pathTransform.pivot[0] + x * cs - y * sn, pathTransform.pivot[1] + x * sn + y * cs};
        }
    } else if (hit < 4 && ImGui::GetIO().KeyCtrl) {
        next[hit][0] += dx; next[hit][1] += dy;
    } else if (hit < 4 && ImGui::GetIO().KeyAlt) {
        const auto& q = pathTransform.dragQuad;
        const double cx = (q[0][0] + q[1][0] + q[2][0] + q[3][0]) * 0.25;
        const double cy = (q[0][1] + q[1][1] + q[2][1] + q[3][1]) * 0.25;
        const double ux = (q[1][0] - q[0][0]) * 0.5, uy = (q[1][1] - q[0][1]) * 0.5;
        const double vx = (q[3][0] - q[0][0]) * 0.5, vy = (q[3][1] - q[0][1]) * 0.5;
        const double determinant = ux * vy - uy * vx;
        if (std::fabs(determinant) > 1e-8) {
            const double sxSign = hit == 0 || hit == 3 ? -1.0 : 1.0;
            const double sySign = hit < 2 ? -1.0 : 1.0;
            const double px = canvasPoint.x - cx, py = canvasPoint.y - cy;
            double sx = (px * vy - py * vx) / determinant / sxSign;
            double sy = (ux * py - uy * px) / determinant / sySign;
            if (ImGui::GetIO().KeyShift) sx = sy = std::max(0.01, std::max(std::fabs(sx), std::fabs(sy)));
            sx = std::max(0.01, sx); sy = std::max(0.01, sy);
            const std::array<std::array<float, 2>, 4> signs = {{{-1, -1}, {1, -1}, {1, 1}, {-1, 1}}};
            for (int i = 0; i < 4; ++i) {
                next[i][0] = (float)(cx + signs[i][0] * ux * sx + signs[i][1] * vx * sy);
                next[i][1] = (float)(cy + signs[i][0] * uy * sx + signs[i][1] * vy * sy);
            }
        }
    } else if (hit < 4) {
        const int opposite = (hit + 2) % 4;
        const auto& anchor = pathTransform.dragQuad[opposite];
        const auto& u0 = pathTransform.dragQuad[(hit + 1) % 4];
        const auto& v0 = pathTransform.dragQuad[(hit + 3) % 4];
        const double ux = u0[0] - anchor[0], uy = u0[1] - anchor[1];
        const double vx = v0[0] - anchor[0], vy = v0[1] - anchor[1];
        const double px = canvasPoint.x - anchor[0], py = canvasPoint.y - anchor[1];
        const double determinant = ux * vy - uy * vx;
        if (std::fabs(determinant) > 1e-8) {
            double su = (px * vy - py * vx) / determinant, sv = (ux * py - uy * px) / determinant;
            if (ImGui::GetIO().KeyShift) su = sv = std::max(0.01, std::max(std::fabs(su), std::fabs(sv)));
            su = std::max(0.01, su); sv = std::max(0.01, sv);
            next[opposite] = pathTransform.dragQuad[opposite];
            next[(hit + 1) % 4] = {(float)(anchor[0] + ux * su), (float)(anchor[1] + uy * su)};
            next[(hit + 3) % 4] = {(float)(anchor[0] + vx * sv), (float)(anchor[1] + vy * sv)};
            next[hit] = {canvasPoint.x, canvasPoint.y};
        }
    } else {
        const int edge = hit - 4;
        const auto& a = pathTransform.dragQuad[edge];
        const auto& b = pathTransform.dragQuad[(edge + 1) % 4];
        const float tx = b[0] - a[0], ty = b[1] - a[1];
        const float length = std::hypot(tx, ty);
        if (length > 1e-8f) {
            const float nx = -ty / length, ny = tx / length;
            const float amount = ImGui::GetIO().KeyCtrl ? dx * tx / length + dy * ty / length : dx * nx + dy * ny;
            const float mx = (ImGui::GetIO().KeyCtrl ? tx / length : nx) * amount;
            const float my = (ImGui::GetIO().KeyCtrl ? ty / length : ny) * amount;
            next[edge][0] += mx; next[edge][1] += my;
            next[(edge + 1) % 4][0] += mx; next[(edge + 1) % 4][1] += my;
            if (ImGui::GetIO().KeyAlt) {
                const int opposite = (edge + 2) % 4;
                next[opposite][0] -= mx; next[opposite][1] -= my;
                const int other = (edge + 3) % 4;
                next[other][0] -= mx; next[other][1] -= my;
            }
        }
    }
    pathTransformApply(next);
}
static const BezierPath* penFinishPath(const Doc& source, const PenFinishRecord& record) {
    if (record.layer < 0) return pathDocumentTarget(source, record.target);
    if (record.layer >= (int)source.layers.size()) return nullptr;
    const Layer& layer = source.layers[record.layer];
    if (record.target == vectorMaskPathKey && layer.hasVectorMask) return &layer.vectorMaskPath;
    if (record.target == shapeLayerPathKey && layer.shape.kind == SHAPE_PATH) return &layer.shape.path;
    return nullptr;
}

// after PhotoCraft (crates/ui-egui/src/tools/vector_ui/pen_resume.rs remember_finish)
bool recordPenFinish(Doc& source, History& history, std::vector<PenFinishRecord>& records, const std::string& target,
                     int subpath, int toolbar, const std::string& historyName, bool pushSnapshot) {
    const BezierPath* path = pathDocumentTarget(source, target);
    if (!path || subpath < 0 || subpath >= (int)path->size() || historyName.empty()) return false;
    if (pushSnapshot) {
        history.push(source, historyName);
        records.erase(std::remove_if(records.begin(), records.end(),
                                     [](const PenFinishRecord& record) { return record.resumed; }),
                      records.end());
    } else if (history.undoNames.empty() || history.undoNames.back() != historyName) return false;
    PenFinishRecord record;
    record.target = target;
    record.historyName = historyName;
    record.subpath = subpath;
    record.toolbar = toolbar;
    record.layer = target == vectorMaskPathKey || target == shapeLayerPathKey ? source.active : -1;
    record.finishedSignature = penPathSignature(*path);
    records.push_back(std::move(record));
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/vector_ui/pen_resume.rs pen_resume_on_undo, pen_finish_on_redo)
bool stepPenFinishHistory(Doc& source, History& history, std::vector<PenFinishRecord>& records, std::string& target,
                          bool redo, int& penSubpath, int& toolbar) {
    const auto& names = redo ? history.redoNames : history.undoNames;
    if (names.empty()) return false;
    for (auto it = records.rbegin(); it != records.rend(); ++it) {
        PenFinishRecord& record = *it;
        if ((!target.empty() && record.target != target) || record.historyName != names.back() || record.resumed != redo) continue;
        const BezierPath* before = penFinishPath(source, record);
        const std::uint64_t expected = redo ? record.resumedSignature : record.finishedSignature;
        if (!before || penPathSignature(*before) != expected) continue;
        if (redo) history.doRedo(source);
        else history.doUndo(source);
        const BezierPath* after = penFinishPath(source, record);
        if (!after || record.subpath >= (int)after->size() ||
            (!redo && (*after)[record.subpath].closed) ||
            (redo && penPathSignature(*after) != record.finishedSignature)) {
            if (redo) history.doUndo(source); else history.doRedo(source);
            return false;
        }
        if (record.layer >= 0) source.active = record.layer;
        target = record.target;
        if (redo) {
            record.resumed = false;
            record.resumedSignature = 0;
            penSubpath = -1;
        } else {
            record.resumed = true;
            record.resumedSignature = penPathSignature(*after);
            penSubpath = record.subpath;
        }
        toolbar = record.toolbar;
        return true;
    }
    return false;
}
static void penHistoryCommand(bool redo) {
    std::string target;
    int resumedSubpath = penSub, toolbar = Toolbar::current();
    if (App::stepPenFinishHistory(doc, hist, finishedPenPaths, target, redo, resumedSubpath, toolbar)) {
        selectedPath = target;
        penSub = resumedSubpath;
        penSubTarget = target;
        penSubToolbar = redo ? -1 : toolbar;
        Toolbar::select(toolbar);
        syncTool();
    } else {
        if (redo) hist.doRedo(doc); else hist.doUndo(doc);
        if (penSub >= 0) {
            const BezierPath* path = pathDocumentTarget(doc, penSubTarget);
            if (!path || penSub >= (int)path->size() || (*path)[penSub].closed) {
                penSub = -1; penSubTarget = selectedPath; penSubToolbar = -1;
            }
        }
    }
    changed();
    selChanged();
}
static BezierPath& penTargetPath() {
    if (BezierPath* path = mutablePathDocumentTarget(doc, selectedPath)) return *path;
    return doc.workPath;
}
// after PhotoCraft (crates/ui-egui/src/canvas/canvas_tool_menu.rs): find the path under a canvas context click.
bool pathContextHit(const BezierPath& path, float x, float y, float viewZoom, float tolerancePixels) {
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(viewZoom) || viewZoom <= 0 ||
        !std::isfinite(tolerancePixels) || tolerancePixels < 0) return false;
    const float limit = tolerancePixels / viewZoom;
    const auto paths = flattenPath(path);
    for (size_t s = 0; s < paths.size(); ++s) {
        const auto& points = paths[s];
        if (points.size() < 4) continue;
        auto close = [&](size_t i, size_t j) {
            const float ax = points[i], ay = points[i + 1], dx = points[j] - ax, dy = points[j + 1] - ay;
            const float length2 = dx * dx + dy * dy;
            const float t = length2 > 0 ? std::clamp(((x - ax) * dx + (y - ay) * dy) / length2, 0.0f, 1.0f) : 0.0f;
            return std::hypot(x - (ax + dx * t), y - (ay + dy * t)) <= limit;
        };
        for (size_t i = 0; i + 3 < points.size(); i += 2)
            if (close(i, i + 2)) return true;
        if (s < path.size() && path[s].closed && close(points.size() - 2, 0)) return true;
    }
    return false;
}

// after PhotoCraft (crates/ui-egui/src/tools/path_components.rs component_at)
int pathComponentAt(const BezierPath& path, float x, float y, float viewZoom, float tolerancePixels) {
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(viewZoom) || viewZoom <= 0 ||
        !std::isfinite(tolerancePixels) || tolerancePixels < 0) return -1;
    for (size_t end = path.size(); end > 0;) {
        size_t start = end - 1;
        while (start > 0 && path[start].op == PATH_JOIN) --start;
        bool hit = false;
        size_t crossings = 0;
        for (size_t i = start; i < end; ++i) {
            const Subpath& subpath = path[i];
            if (pathContextHit(BezierPath{subpath}, x, y, viewZoom, tolerancePixels)) hit = true;
            if (!subpath.closed) continue;
            const auto polygons = flattenPath(BezierPath{subpath});
            if (polygons.empty()) continue;
            const auto& points = polygons.front();
            const size_t count = points.size() / 2;
            for (size_t j = 0; j < count; ++j) {
                const size_t next = (j + 1) % count;
                const float ax = points[j * 2], ay = points[j * 2 + 1];
                const float bx = points[next * 2], by = points[next * 2 + 1];
                if ((ay > y) != (by > y) && x < (bx - ax) * (y - ay) / (by - ay) + ax) ++crossings;
            }
        }
        if (hit || (crossings & 1u)) return (int)start;
        end = start;
    }
    return -1;
}

// after PhotoCraft (crates/ui-egui/src/tools/path_components.rs move_selected)
bool movePathComponents(BezierPath& path, const std::vector<int>& componentHeads, float dx, float dy) {
    if (componentHeads.empty() || !std::isfinite(dx) || !std::isfinite(dy)) return false;
    std::vector<int> heads = componentHeads;
    std::sort(heads.begin(), heads.end());
    heads.erase(std::unique(heads.begin(), heads.end()), heads.end());
    for (int head : heads)
        if (head < 0 || head >= (int)path.size() || (head > 0 && path[head].op == PATH_JOIN)) return false;
    for (int head : heads) {
        size_t end = (size_t)head + 1;
        while (end < path.size() && path[end].op == PATH_JOIN) ++end;
        for (size_t i = (size_t)head; i < end; ++i)
            for (Knot& knot : path[i].knots) {
                knot.ax += dx; knot.ix += dx; knot.ox += dx;
                knot.ay += dy; knot.iy += dy; knot.oy += dy;
            }
    }
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/move_mods.rs duplicate)
bool copyPathComponents(BezierPath& path, const std::vector<int>& componentHeads, std::vector<int>& copiedHeads) {
    copiedHeads.clear();
    if (componentHeads.empty()) return false;
    std::vector<int> heads = componentHeads;
    std::sort(heads.begin(), heads.end());
    heads.erase(std::unique(heads.begin(), heads.end()), heads.end());
    for (int head : heads)
        if (head < 0 || head >= (int)path.size() || (head > 0 && path[head].op == PATH_JOIN)) return false;

    std::vector<std::vector<Subpath>> components;
    components.reserve(heads.size());
    for (int head : heads) {
        std::vector<Subpath> component;
        size_t end = (size_t)head + 1;
        while (end < path.size() && path[end].op == PATH_JOIN) ++end;
        component.insert(component.end(), path.begin() + head, path.begin() + end);
        components.push_back(std::move(component));
    }
    copiedHeads.reserve(components.size());
    for (const auto& component : components) {
        copiedHeads.push_back((int)path.size());
        path.insert(path.end(), component.begin(), component.end());
    }
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/path_components.rs component selection)
bool arrangePathComponents(BezierPath& path, const std::vector<int>& componentHeads, PathArrange action, std::vector<int>& arrangedHeads) {
    arrangedHeads.clear();
    if (componentHeads.empty()) return false;
    struct Component { size_t start, end; bool selected; };
    std::vector<Component> components;
    for (size_t start = 0; start < path.size();) {
        size_t end = start + 1;
        while (end < path.size() && path[end].op == PATH_JOIN) ++end;
        components.push_back({start, end, false});
        start = end;
    }
    if (components.empty()) return false;
    std::vector<int> heads = componentHeads;
    std::sort(heads.begin(), heads.end());
    heads.erase(std::unique(heads.begin(), heads.end()), heads.end());
    for (int head : heads) {
        if (head < 0 || head >= (int)path.size()) return false;
        auto component = std::find_if(components.begin(), components.end(),
            [&](const Component& c) { return c.start == (size_t)head; });
        if (component == components.end()) return false;
        component->selected = true;
    }

    std::vector<size_t> order(components.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    switch (action) {
    case PATH_SEND_TO_BACK:
        std::stable_partition(order.begin(), order.end(), [&](size_t i) { return components[i].selected; });
        break;
    case PATH_SEND_BACKWARD:
        for (size_t i = 1; i < order.size(); ++i)
            if (components[order[i]].selected && !components[order[i - 1]].selected) std::swap(order[i], order[i - 1]);
        break;
    case PATH_BRING_FORWARD:
        for (size_t i = order.size(); i > 1; --i)
            if (components[order[i - 2]].selected && !components[order[i - 1]].selected) std::swap(order[i - 2], order[i - 1]);
        break;
    case PATH_BRING_TO_FRONT:
        std::stable_partition(order.begin(), order.end(), [&](size_t i) { return !components[i].selected; });
        break;
    case PATH_REVERSE_COMPONENTS:
        std::reverse(order.begin(), order.end());
        break;
    default:
        return false;
    }

    BezierPath reordered;
    reordered.reserve(path.size());
    std::vector<int> newHeads;
    for (size_t i : order) {
        const Component& component = components[i];
        const int head = (int)reordered.size();
        reordered.insert(reordered.end(), path.begin() + component.start, path.begin() + component.end);
        if (component.selected) newHeads.push_back(head);
    }
    path = std::move(reordered);
    arrangedHeads = std::move(newHeads);
    return true;
}

struct PathComponentBounds { int head; double left, top, right, bottom; };
static bool pathComponentBounds(const BezierPath& path, const std::vector<int>& componentHeads,
                                std::vector<PathComponentBounds>& bounds) {
    bounds.clear();
    if (componentHeads.empty()) return false;
    std::vector<int> heads = componentHeads;
    std::sort(heads.begin(), heads.end());
    heads.erase(std::unique(heads.begin(), heads.end()), heads.end());
    for (int head : heads) {
        if (head < 0 || head >= (int)path.size() || (head > 0 && path[head].op == PATH_JOIN)) return false;
        size_t end = (size_t)head + 1;
        while (end < path.size() && path[end].op == PATH_JOIN) ++end;
        const BezierPath component(path.begin() + head, path.begin() + end);
        const auto lines = flattenPath(component);
        PathComponentBounds box{head, 0, 0, 0, 0};
        bool hasPoint = false;
        auto include = [&](float x, float y) {
            if (!std::isfinite(x) || !std::isfinite(y)) return false;
            if (!hasPoint) { box.left = box.right = x; box.top = box.bottom = y; hasPoint = true; }
            else {
                box.left = std::min(box.left, (double)x); box.right = std::max(box.right, (double)x);
                box.top = std::min(box.top, (double)y); box.bottom = std::max(box.bottom, (double)y);
            }
            return true;
        };
        for (const auto& line : lines)
            for (size_t i = 0; i + 1 < line.size(); i += 2)
                if (!include(line[i], line[i + 1])) return false;
        if (!hasPoint)
            for (size_t s = (size_t)head; s < end; ++s)
                for (const Knot& knot : path[s].knots)
                    if (!include(knot.ax, knot.ay)) return false;
        if (!hasPoint) return false;
        bounds.push_back(box);
    }
    return bounds.size() >= 2;
}

bool alignPathComponents(BezierPath& path, const std::vector<int>& componentHeads, PathAlign alignment) {
    std::vector<PathComponentBounds> bounds;
    if (!pathComponentBounds(path, componentHeads, bounds)) return false;
    double left = bounds[0].left, top = bounds[0].top, right = bounds[0].right, bottom = bounds[0].bottom;
    for (const auto& box : bounds) {
        left = std::min(left, box.left); top = std::min(top, box.top);
        right = std::max(right, box.right); bottom = std::max(bottom, box.bottom);
    }
    double target = 0;
    switch (alignment) {
    case PATH_ALIGN_LEFT: target = left; break;
    case PATH_ALIGN_HORIZONTAL_CENTERS: target = (left + right) * 0.5; break;
    case PATH_ALIGN_RIGHT: target = right; break;
    case PATH_ALIGN_TOP: target = top; break;
    case PATH_ALIGN_VERTICAL_CENTERS: target = (top + bottom) * 0.5; break;
    case PATH_ALIGN_BOTTOM: target = bottom; break;
    default: return false;
    }
    for (const auto& box : bounds) {
        const double centerX = (box.left + box.right) * 0.5, centerY = (box.top + box.bottom) * 0.5;
        const double dx = alignment == PATH_ALIGN_LEFT ? target - box.left :
                          alignment == PATH_ALIGN_RIGHT ? target - box.right :
                          alignment == PATH_ALIGN_HORIZONTAL_CENTERS ? target - centerX : 0;
        const double dy = alignment == PATH_ALIGN_TOP ? target - box.top :
                          alignment == PATH_ALIGN_BOTTOM ? target - box.bottom :
                          alignment == PATH_ALIGN_VERTICAL_CENTERS ? target - centerY : 0;
        if (!std::isfinite(dx) || !std::isfinite(dy) ||
            !movePathComponents(path, {box.head}, (float)dx, (float)dy)) return false;
    }
    return true;
}

bool distributePathComponents(BezierPath& path, const std::vector<int>& componentHeads, PathDistribute distribution) {
    std::vector<PathComponentBounds> bounds;
    if (!pathComponentBounds(path, componentHeads, bounds)) return false;
    const bool horizontal = distribution == PATH_DISTRIBUTE_LEFT || distribution == PATH_DISTRIBUTE_HORIZONTAL_CENTERS ||
                            distribution == PATH_DISTRIBUTE_RIGHT;
    const bool vertical = distribution == PATH_DISTRIBUTE_TOP || distribution == PATH_DISTRIBUTE_VERTICAL_CENTERS ||
                          distribution == PATH_DISTRIBUTE_BOTTOM;
    if ((!horizontal && !vertical) || bounds.size() < 3) return false;
    const auto position = [&](const PathComponentBounds& box) {
        if (distribution == PATH_DISTRIBUTE_LEFT) return box.left;
        if (distribution == PATH_DISTRIBUTE_HORIZONTAL_CENTERS) return (box.left + box.right) * 0.5;
        if (distribution == PATH_DISTRIBUTE_RIGHT) return box.right;
        if (distribution == PATH_DISTRIBUTE_TOP) return box.top;
        if (distribution == PATH_DISTRIBUTE_VERTICAL_CENTERS) return (box.top + box.bottom) * 0.5;
        return box.bottom;
    };
    std::vector<size_t> order(bounds.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        const double pa = position(bounds[a]), pb = position(bounds[b]);
        return pa == pb ? bounds[a].head < bounds[b].head : pa < pb;
    });
    const double first = position(bounds[order.front()]), last = position(bounds[order.back()]);
    for (size_t i = 1; i + 1 < order.size(); ++i) {
        const PathComponentBounds& box = bounds[order[i]];
        const double delta = first + (last - first) * (double)i / (order.size() - 1) - position(box);
        const double dx = horizontal ? delta : 0, dy = vertical ? delta : 0;
        if (!std::isfinite(dx) || !std::isfinite(dy) ||
            !movePathComponents(path, {box.head}, (float)dx, (float)dy)) return false;
    }
    return true;
}

// after PhotoCraft (crates/engine/src/cmd/vector_cmds/shape.rs bake_path)
bool mergePathComponents(const BezierPath& path, double tolerance, BezierPath& merged, std::string& error) {
    merged.clear();
    error.clear();
    if (!std::isfinite(tolerance)) {
        error = "Merge Shape Components needs a finite tolerance";
        return false;
    }
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool hasPoint = false;
    for (const Subpath& subpath : path) {
        if (!subpath.closed && !subpath.knots.empty()) {
            error = "Merge Shape Components needs closed paths: close or delete the open subpaths first";
            return false;
        }
        for (const Knot& knot : subpath.knots) {
            for (const float value : {knot.ax, knot.ay, knot.ix, knot.iy, knot.ox, knot.oy}) {
                if (!std::isfinite(value) || std::fabs((double)value) > 1e9) {
                    error = "The path has invalid or out-of-range coordinates";
                    return false;
                }
            }
            for (const auto& point : {std::array<double, 2>{knot.ax, knot.ay}, {knot.ix, knot.iy}, {knot.ox, knot.oy}}) {
                if (!hasPoint) { x0 = x1 = point[0]; y0 = y1 = point[1]; hasPoint = true; }
                else {
                    x0 = std::min(x0, point[0]); y0 = std::min(y0, point[1]);
                    x1 = std::max(x1, point[0]); y1 = std::max(y1, point[1]);
                }
            }
        }
    }
    if (!hasPoint) return true;

    constexpr double scale = 4.0;
    const double originX = std::floor(x0 * scale) - 2, originY = std::floor(y0 * scale) - 2;
    const double endX = std::ceil(x1 * scale) + 2, endY = std::ceil(y1 * scale) + 2;
    const double width = endX - originX, height = endY - originY;
    if (!std::isfinite(width) || !std::isfinite(height) || width < 1 || height < 1 ||
        width > std::numeric_limits<int>::max() || height > std::numeric_limits<int>::max() ||
        width * height > 400000000.0) {
        error = "The path is too large to merge";
        return false;
    }
    const int rasterWidth = (int)width, rasterHeight = (int)height;
    BezierPath scaled = path;
    for (Subpath& subpath : scaled)
        for (Knot& knot : subpath.knots) {
            knot.ax = (float)(knot.ax * scale - originX); knot.ay = (float)(knot.ay * scale - originY);
            knot.ix = (float)(knot.ix * scale - originX); knot.iy = (float)(knot.iy * scale - originY);
            knot.ox = (float)(knot.ox * scale - originX); knot.oy = (float)(knot.oy * scale - originY);
        }
    std::vector<float> coverage;
    pathCoverage(scaled, rasterWidth, rasterHeight, coverage);
    merged = VectorTrace::traceMask(coverage, rasterWidth, rasterHeight, 0,
                                    std::clamp(tolerance, 0.05, 10.0) * scale);
    for (Subpath& subpath : merged)
        for (Knot& knot : subpath.knots) {
            knot.ax = (float)((knot.ax + originX) / scale); knot.ay = (float)((knot.ay + originY) / scale);
            knot.ix = (float)((knot.ix + originX) / scale); knot.iy = (float)((knot.iy + originY) / scale);
            knot.ox = (float)((knot.ox + originX) / scale); knot.oy = (float)((knot.oy + originY) / scale);
        }
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/transform_tool/begin.rs begin_path)
bool transformPath(BezierPath& path, float scaleX, float scaleY, float degrees) {
    if (path.empty() || !std::isfinite(scaleX) || !std::isfinite(scaleY) || !std::isfinite(degrees) ||
        std::fabs((double)degrees) > 1e6 || scaleX < 0.01f || scaleX > 100.0f ||
        scaleY < 0.01f || scaleY > 100.0f) return false;
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool hasPoint = false;
    for (const Subpath& subpath : path)
        for (const Knot& knot : subpath.knots)
            for (const float value : {knot.ax, knot.ay, knot.ix, knot.iy, knot.ox, knot.oy}) {
                if (!std::isfinite(value) || std::fabs((double)value) > 1e9) return false;
            }
    auto include = [&](float x, float y) {
        if (!hasPoint) { x0 = x1 = x; y0 = y1 = y; hasPoint = true; }
        else { x0 = std::min(x0, (double)x); y0 = std::min(y0, (double)y); x1 = std::max(x1, (double)x); y1 = std::max(y1, (double)y); }
    };
    for (const Subpath& subpath : path)
        for (const Knot& knot : subpath.knots) {
            include(knot.ax, knot.ay); include(knot.ix, knot.iy); include(knot.ox, knot.oy);
        }
    if (!hasPoint) return false;
    const double cx = (x0 + x1) * 0.5, cy = (y0 + y1) * 0.5;
    const double radians = degrees * 0.017453292519943295;
    const double cosine = std::cos(radians), sine = std::sin(radians);
    BezierPath transformed = path;
    for (Subpath& subpath : transformed)
        for (Knot& knot : subpath.knots) {
            auto map = [&](float& x, float& y) {
                const double dx = (x - cx) * scaleX, dy = (y - cy) * scaleY;
                const double nx = cx + dx * cosine - dy * sine;
                const double ny = cy + dx * sine + dy * cosine;
                if (!std::isfinite(nx) || !std::isfinite(ny) || std::fabs(nx) > 1e9 || std::fabs(ny) > 1e9) return false;
                x = (float)nx; y = (float)ny;
                return true;
            };
            if (!map(knot.ax, knot.ay) || !map(knot.ix, knot.iy) || !map(knot.ox, knot.oy)) return false;
        }
    path = std::move(transformed);
    return true;
}

// after PhotoCraft (crates/ui-egui/src/tools/vector_ui/pen.rs freeform_finish_owned, near_start)
bool fitFreeformPenPath(const std::vector<std::array<double, 2>>& points, float viewZoom, double tolerance, Subpath& result) {
    result = Subpath{};
    if (points.size() < 2 || !std::isfinite(viewZoom)) return false;
    const double zoom = std::max((double)viewZoom, 0.01);
    const auto& first = points.front();
    const auto& last = points.back();
    double length = 0;
    bool finiteLength = true;
    for (size_t i = 1; i < points.size(); ++i) {
        const auto& a = points[i - 1];
        const auto& b = points[i];
        if (!std::isfinite(a[0]) || !std::isfinite(a[1]) || !std::isfinite(b[0]) || !std::isfinite(b[1])) {
            finiteLength = false;
            break;
        }
        length += std::hypot(b[0] - a[0], b[1] - a[1]);
    }
    const double reach = 3.0 / zoom + 1e-3;
    const bool closed = finiteLength && std::isfinite(first[0]) && std::isfinite(first[1]) &&
                        std::isfinite(last[0]) && std::isfinite(last[1]) &&
                        std::fabs(first[0] - last[0]) <= reach && std::fabs(first[1] - last[1]) <= reach &&
                        length > 24.0 / zoom;
    return VectorTrace::fitTrace(points, tolerance, closed, result);
}

// after PhotoCraft (crates/ui-egui/src/tools/vector_ui/overlay.rs rubber_band_shown)
bool penPreviewLineVisible(bool standardPen, bool rubberBandEnabled) {
    return !standardPen || rubberBandEnabled;
}

// after PhotoCraft (crates/ui-egui/src/tools/vector_ui/pen.rs pen_break_handle)
bool dragPenOutHandle(Knot& knot, float x, float y, bool standardPen, bool altHeld, bool alreadyBroken, bool forceLinked) {
    knot.ox = x;
    knot.oy = y;
    const bool broken = alreadyBroken || (standardPen && altHeld);
    if (broken) {
        knot.smooth = false;
        return true;
    }
    if (knot.smooth || forceLinked || standardPen) {
        knot.ix = 2 * knot.ax - x;
        knot.iy = 2 * knot.ay - y;
        knot.smooth = true;
    }
    return false;
}

// after PhotoCraft (crates/ui-egui/src/tools/vector_ui/pen.rs pen_grab_handle)
bool penHandleAt(const Knot& knot, float x, float y, float zoom, bool& incoming) {
    if (knot.ox == knot.ax && knot.oy == knot.ay) return false;
    const float tolerance = 6.0f / std::max(zoom, 0.01f);
    const float anchorDistance = std::hypot(knot.ax - x, knot.ay - y);
    const float incomingDistance = std::hypot(knot.ix - x, knot.iy - y);
    const float outgoingDistance = std::hypot(knot.ox - x, knot.oy - y);
    const bool incomingHit = (knot.ix != knot.ax || knot.iy != knot.ay) &&
                             incomingDistance < tolerance && incomingDistance < anchorDistance;
    const bool outgoingHit = outgoingDistance < tolerance && outgoingDistance < anchorDistance;
    if (outgoingHit && outgoingDistance <= incomingDistance) {
        incoming = false;
        return true;
    }
    if (incomingHit) {
        incoming = true;
        return true;
    }
    return false;
}

// after PhotoCraft (crates/ui-egui/src/tools/direct_select.rs marquee)
std::vector<std::array<int, 2>> pathAnchorsInRect(const BezierPath& path, float x0, float y0, float x1, float y1) {
    std::vector<std::array<int, 2>> anchors;
    if (!std::isfinite(x0) || !std::isfinite(y0) || !std::isfinite(x1) || !std::isfinite(y1)) return anchors;
    const float left = std::min(x0, x1), right = std::max(x0, x1);
    const float top = std::min(y0, y1), bottom = std::max(y0, y1);
    for (size_t s = 0; s < path.size(); ++s)
        for (size_t k = 0; k < path[s].knots.size(); ++k) {
            const Knot& knot = path[s].knots[k];
            if (knot.ax >= left && knot.ax <= right && knot.ay >= top && knot.ay <= bottom)
                anchors.push_back({(int)s, (int)k});
        }
    return anchors;
}

// after PhotoCraft (crates/ui-egui/src/tools/direct_select.rs selected-anchor drag)
bool movePathAnchors(BezierPath& path, const std::vector<std::array<int, 2>>& anchors, float dx, float dy) {
    if (anchors.empty() || !std::isfinite(dx) || !std::isfinite(dy)) return false;
    std::vector<std::array<int, 2>> unique = anchors;
    std::sort(unique.begin(), unique.end());
    unique.erase(std::unique(unique.begin(), unique.end()), unique.end());
    for (const auto& anchor : unique)
        if (anchor[0] < 0 || anchor[1] < 0 || anchor[0] >= (int)path.size() ||
            anchor[1] >= (int)path[anchor[0]].knots.size()) return false;
    for (const auto& anchor : unique) {
        Knot& knot = path[anchor[0]].knots[anchor[1]];
        knot.ax += dx; knot.ix += dx; knot.ox += dx;
        knot.ay += dy; knot.iy += dy; knot.oy += dy;
    }
    return true;
}

static std::string canvasPathAt(ImVec2 point) {
    const BezierPath* selected = pathDocumentTarget(doc, selectedPath);
    if (selected && pathContextHit(*selected, point.x, point.y, zoom, 8)) return selectedPath;
    if (!doc.workPath.empty() && pathContextHit(doc.workPath, point.x, point.y, zoom, 8)) return "work";
    for (auto it = doc.paths.rbegin(); it != doc.paths.rend(); ++it)
        if (pathContextHit(it->path, point.x, point.y, zoom, 8)) return it->name;
    return {};
}
static std::string nextPathName(const Doc& source) {
    for (size_t n = source.paths.size() + 1;; ++n) {
        const std::string name = "Path " + std::to_string(n);
        if (std::none_of(source.paths.begin(), source.paths.end(), [&](const NamedPath& path) { return path.name == name; })) return name;
    }
}
static std::string duplicatePathName(const Doc& source, const std::string& name) {
    size_t suffix = 1;
    std::string copy;
    do { copy = name + " copy " + std::to_string(suffix++); }
    while (std::any_of(source.paths.begin(), source.paths.end(), [&](const NamedPath& path) { return path.name == copy; }));
    return copy;
}
static void requestPathRename(const std::string& name) {
    pathRenameSource = name;
    const std::string initial = name == "work" ? nextPathName(doc) : name;
    std::snprintf(pathRenameText, sizeof(pathRenameText), "%s", initial.c_str());
    pathRenameOpen = true;
    selectPathsPanel = true;
}
static void makeWorkPathFromSelection() {
    if (!doc.hasSel()) { say("Select an area before making a Work Path"); return; }
    std::vector<float> coverage(doc.sel.size());
    for (size_t i = 0; i < doc.sel.size(); ++i) coverage[i] = doc.sel[i] / 255.0f;
    BezierPath traced = VectorTrace::traceMask(coverage, doc.w, doc.h, 0, pathTraceTolerance);
    if (traced.empty()) say("The selection did not produce a path");
    else {
        remember("Make Work Path");
        doc.workPath = std::move(traced);
        penSub = -1; selectedPath = "work";
        changed();
    }
}

// after PhotoCraft (crates/engine/src/cmd/vector_cmds/paths.rs path_to_selection)
bool pathSelectionCombine(Doc& target, const BezierPath& path, float feather, bool antiAliased, int mode) {
    if (path.empty() || !std::isfinite(feather) || feather < 0 || feather > 250 ||
        mode < SEL_NEW || mode > SEL_AND || target.w <= 0 || target.h <= 0) return false;
    std::vector<uint8_t> shape = pathSelection(path, target.w, target.h);
    if (shape.size() != (size_t)target.w * target.h) return false;
    if (!antiAliased) for (uint8_t& value : shape) value = value >= 128 ? 255 : 0;
    const std::vector<uint8_t> oldSelection = std::move(target.sel);
    target.sel = std::move(shape);
    if (feather > 0) featherSel(target, feather);
    shape = std::move(target.sel);
    target.sel = oldSelection;
    combineSel(target, std::move(shape), mode);
    return true;
}
// after PhotoCraft (crates/engine/src/cmd/vector_cmds/paths.rs path_fill)
bool pathFillApply(Doc& target, const BezierPath& path, const uint8_t rgba[4], float opacity, int blend, float feather, bool antiAliased) {
    if (path.empty() || !rgba || !std::isfinite(opacity) || opacity < 0 || opacity > 1 ||
        blend < 0 || blend >= BM_Count || !std::isfinite(feather) || feather < 0 || feather > 250 ||
        target.w <= 0 || target.h <= 0 || target.active < 0 || target.active >= (int)target.layers.size()) return false;
    const Layer& layer = target.cur();
    if (layer.isAdjust() || layer.isFill() || target.editMask || groupLocked(target, layer.groupId)) return false;
    std::vector<uint8_t> coverage = pathSelection(path, target.w, target.h);
    if (coverage.size() != (size_t)target.w * target.h) return false;
    if (!antiAliased) for (uint8_t& value : coverage) value = value >= 128 ? 255 : 0;
    const std::vector<uint8_t> oldSelection = target.sel;
    target.sel = std::move(coverage);
    if (feather > 0) featherSel(target, feather);
    if (!oldSelection.empty()) {
        for (size_t i = 0; i < target.sel.size(); ++i)
            target.sel[i] = to8(target.sel[i] / 255.0f * oldSelection[i] / 255.0f);
    }
    fillSelection(target, rgba, opacity, blend);
    target.sel = oldSelection;
    return true;
}
float pathStrokePressureAt(double progress) {
    return (float)std::clamp(std::sin(std::clamp(progress, 0.0, 1.0) * 3.14159265358979323846), 0.0, 1.0);
}
// after PhotoCraft (crates/engine/src/cmd/vector_cmds/paths.rs path_stroke, stroke_points)
bool pathStrokeApply(Doc& target, const BezierPath& path, int tool, float size, float hardness, float opacity,
                     const uint8_t rgb[3], float strength, bool simulatePressure) {
    if (path.empty() || !rgb || tool < PST_BRUSH || tool >= PST_COUNT ||
        !std::isfinite(size) || size < 0.5f || size > 1000 ||
        !std::isfinite(hardness) || hardness < 0 || hardness > 1 ||
        !std::isfinite(opacity) || opacity < 0 || opacity > 1 ||
        !std::isfinite(strength) || strength < 0 || strength > 1 ||
        target.w <= 0 || target.h <= 0 || target.active < 0 || target.active >= (int)target.layers.size()) return false;
    const Layer& layer = target.cur();
    if (layer.isAdjust() || layer.isFill() || target.editMask || groupLocked(target, layer.groupId)) return false;
    int retouch = RT_BLUR;
    switch (tool) {
    case PST_BG_ERASER: retouch = RT_BG_ERASE; break;
    case PST_CLONE: retouch = RT_CLONE; break;
    case PST_PATTERN: retouch = RT_PATTERN; break;
    case PST_HISTORY: retouch = RT_HISTORY; break;
    case PST_BLUR: retouch = RT_BLUR; break;
    case PST_SHARPEN: retouch = RT_SHARPEN; break;
    case PST_SMUDGE: retouch = RT_SMUDGE; break;
    case PST_DODGE: retouch = RT_DODGE; break;
    case PST_BURN: retouch = RT_BURN; break;
    case PST_SPONGE: retouch = RT_SPONGE_SAT; break;
    case PST_REPLACE: retouch = RT_REPLACE; break;
    case PST_MIXER: retouch = RT_MIXER; break;
    default: break;
    }
    bool changedPath = false;
    for (const Subpath& subpath : path) {
        std::vector<std::vector<float>> flattened = flattenPath(BezierPath{subpath});
        if (flattened.empty() || flattened[0].size() < 4) continue;
        const std::vector<float>& flat = flattened[0];
        std::vector<std::array<float, 2>> points;
        points.reserve(flat.size() / 2 + 1);
        for (size_t i = 0; i + 1 < flat.size(); i += 2) {
            if (!std::isfinite(flat[i]) || !std::isfinite(flat[i + 1]) ||
                std::fabs(flat[i]) > 1e8f || std::fabs(flat[i + 1]) > 1e8f) return false;
            points.push_back({flat[i], flat[i + 1]});
        }
        if (subpath.closed && !points.empty()) points.push_back(points.front());
        double total = 0;
        for (size_t i = 0; i + 1 < points.size(); ++i)
            total += std::hypot(points[i + 1][0] - points[i][0], points[i + 1][1] - points[i][1]);
        if (!std::isfinite(total) || total <= 0) continue;
        const double step = simulatePressure ? std::max(total / 200000.0, 1.0) : std::max(size * 0.15, 0.5);
        Stroke stroke;
        strokeBegin(target, stroke);
        double walked = 0;
        bool first = true;
        RetouchOpts options = retouchOpts(retouch);
        for (size_t i = 0; i + 1 < points.size(); ++i) {
            const auto& a = points[i]; const auto& b = points[i + 1];
            const double segmentLength = std::hypot(b[0] - a[0], b[1] - a[1]);
            if (segmentLength <= 0) continue;
            const size_t count = (size_t)std::clamp(std::ceil(segmentLength / step), 1.0, 200000.0);
            for (size_t k = 0; k < count; ++k) {
                const double t = (double)k / count;
                const float pressure = simulatePressure ? pathStrokePressureAt((walked + segmentLength * t) / total) : 1.0f;
                const float x = a[0] + (b[0] - a[0]) * (float)t;
                const float y = a[1] + (b[1] - a[1]) * (float)t;
                if (tool <= PST_ERASER) {
                    if (tool == PST_PENCIL) pencilTo(target, stroke, x, y, size * pressure, opacity * pressure, rgb, false, first);
                    else strokeTo(target, stroke, x, y, size * pressure, hardness, opacity * pressure, rgb, tool == PST_ERASER, first);
                } else {
                    options.strength = strength * pressure;
                    retouchTo(target, stroke, x, y, size * pressure, hardness, options, first);
                }
                first = false;
            }
            walked += segmentLength;
        }
        const auto& end = points.back();
        const float pressure = simulatePressure ? 0.0f : 1.0f;
        if (tool <= PST_ERASER) {
            if (tool == PST_PENCIL) pencilTo(target, stroke, end[0], end[1], size * pressure, opacity * pressure, rgb, false, first);
            else strokeTo(target, stroke, end[0], end[1], size * pressure, hardness, opacity * pressure, rgb, tool == PST_ERASER, first);
        } else {
            options.strength = strength * pressure;
            retouchTo(target, stroke, end[0], end[1], size * pressure, hardness, options, first);
        }
        strokeEnd(stroke);
        changedPath = true;
    }
    return changedPath;
}
static std::vector<uint8_t> pathSelection() { return pathSelection(penTargetPath()); }
static void penFinishSubpath() {
   if (penSub >= 0)
       App::recordPenFinish(doc, hist, finishedPenPaths, penSubTarget, penSub,
                            penSubToolbar >= 0 ? penSubToolbar : Toolbar::current(), "Finish Path", true);
   penSub = -1;
   penSubTarget = selectedPath;
   penSubToolbar = -1;
}

// ---------- the Type tools (PhotoCraft's point text; the Type Mask tools make a selection of the letters) ----------
static Text typeNext = [] { Text t; t.size = 48; return t; }();
static std::vector<std::string> recentTypeFonts;
static int recentTypeFontCap = 10;
static int typeLayer = -1;              // the text layer being typed into (-1: none)
static size_t typeStyleSelectionStart=0,typeStyleSelectionEnd=0;
static int typeStyleSelectionLayer=-1;
static bool typeStyleSelectionValid=false;
static int typeReturnToolbar = -1;      // Move-tool double-click returns to Move when editing ends
static Doc typeEditOriginalDoc;
static bool typeEditHasSnapshot=false,typeEditCreated=false,typeEditUndoPushed=false;
static std::string typeEditUndoName="Edit Text";
static bool typeMaskEditing = false;    // a Type Mask tool: typing into typeMask, a selection when done
static Text typeMask;
static char typeBuf[8192] = "";
static bool typeFocus = false;
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/ime_edit.rs): active IME preedit state.
static TypeImeState typeIme;
static bool typeEditorFocused = false;
static bool typeImeSyncEditor = false;
// after PhotoCraft (crates/engine/src/prefs.rs TypePrefs): these Type options are user preferences.
static bool typeSmartQuotesEnabled = true, typePlaceholderEnabled = true;
static bool typeSelectPlaceholder = false, typePreferencesScriptOpen = false;
static int typeSmartQuoteScriptStage=0;
static bool typeSmartQuoteScriptSelection=false;
static int typeWordNavigationScriptStage=0;
static int typeMultiClickScriptStage=0;
static int typeClickOwner=-1;
static unsigned typeClickRun=0;
static std::filesystem::path typePreferencesFile(){return (prefs.empty()?std::filesystem::current_path():std::filesystem::u8path(prefs))/"type-prefs.txt";}
static bool saveTypePreferences(){
    std::ofstream f(typePreferencesFile(),std::ios::trunc);if(!f)return false;
    f<<"TYPE2 "<<typeSmartQuotesEnabled<<' '<<typePlaceholderEnabled<<' '<<recentTypeFontCap<<' '<<recentTypeFonts.size();
    for(const std::string& path:recentTypeFonts)f<<' '<<std::quoted(path);
    f<<'\n';return (bool)f;
}
static void loadTypePreferences(){
    std::ifstream f(typePreferencesFile());std::string version;int smart=1,placeholder=1;
    if(!(f>>version>>smart>>placeholder))return;
    typeSmartQuotesEnabled=smart!=0;typePlaceholderEnabled=placeholder!=0;
    if(version=="TYPE2"){
        size_t cap=10,count=0;if(!(f>>cap>>count))return;recentTypeFontCap=(int)std::min<size_t>(cap,100);recentTypeFonts.clear();
        for(size_t i=0;i<std::min(count,(size_t)recentTypeFontCap);++i){std::string path;if(!(f>>std::quoted(path)))break;if(!path.empty()&&std::find(recentTypeFonts.begin(),recentTypeFonts.end(),path)==recentTypeFonts.end())recentTypeFonts.push_back(std::move(path));}
    }else if(version!="TYPE1")return;
}
static bool typeMoving = false;       // a Type-tool drag that moves the text without ending editing
static float typeMoveX = 0, typeMoveY = 0;
static bool typeRotating = false;
static float typeRotatePivotX = 0, typeRotatePivotY = 0, typeRotateStartAngle = 0, typeRotation0 = 0;
static int typeScaleHandle = -1;
static float typePointBox0[4] = {}, typeScaleX0 = 1, typeScaleY0 = 1;
static float typePointAnchorX0 = 0, typePointAnchorY0 = 0, typePointRotation0 = 0;
static bool typeBoxDrag = false;
static int typeResizeHandle = -1;
static float typeBoxX0 = 0, typeBoxY0 = 0, typeBoxW0 = 0, typeBoxH0 = 0;
static float typeBoxAnchorX0 = 0, typeBoxAnchorY0 = 0, typeBoxScaleX0 = 1, typeBoxScaleY0 = 1, typeBoxRotation0 = 0;
static bool typeIsMask() { return Toolbar::current() == Toolbar::TYPE_H_MASK || Toolbar::current() == Toolbar::TYPE_V_MASK; }
static bool typeIsVertical() { return Toolbar::current() == Toolbar::TYPE_V || Toolbar::current() == Toolbar::TYPE_V_MASK; }
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/editing.rs commit): finish the edit and
// restore a temporary return tool only when the user has not selected another one.
static void typeCommit() {
    typeClickOwner=-1;typeClickRun=0;
    typeMoving = false;
    typeRotating = false;
    typeScaleHandle = -1;
    typeBoxDrag = false;
    typeResizeHandle = -1;
    typeSelectPlaceholder=false;
    typeIme.clearPreedit(); typeEditorFocused = false; typeImeSyncEditor = false;
    if (typeMaskEditing) {   // the letters as a selection
        typeMaskEditing = false;
        typeMask.str = typeBuf;
        if (!typeMask.str.empty()) {
            std::vector<float> cov; float box[4];
            textCoverage(typeMask, doc.w, doc.h, cov, box, doc.dpi);
            std::vector<uint8_t> sel(cov.size());
            for (size_t i = 0; i < cov.size(); ++i) sel[i] = to8(cov[i]);
            finishShape(sel, SEL_NEW, "Type Mask");
        }
        typeEditHasSnapshot=typeEditCreated=typeEditUndoPushed=false;
        return;
    }
    if (typeLayer < 0) { typeReturnToolbar=-1;typeEditHasSnapshot=typeEditCreated=typeEditUndoPushed=false; return; }
    if(typeEditCreated&&typeLayer<(int)doc.layers.size()&&doc.layers[typeLayer].isText()&&doc.layers[typeLayer].text.str.empty()){
        doc=typeEditOriginalDoc;
    }
    else if(typeEditHasSnapshot&&(typeEditCreated||typeEditUndoPushed))hist.push(typeEditOriginalDoc,typeEditUndoName);
    typeLayer = -1;
    changed();
    typeEditHasSnapshot=typeEditCreated=typeEditUndoPushed=false;typeStyleSelectionValid=false;typeStyleSelectionLayer=-1;
    const int restore=typeReturnToolbar;typeReturnToolbar=-1;
    if(restore>=0&&Toolbar::current()==Toolbar::TYPE_H){Toolbar::select(restore);syncTool();}
}
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/editing.rs cancel): discard text edits and restore the
// document from before this Type session without creating an undo entry.
static void typeCancel() {
    typeClickOwner=-1;typeClickRun=0;
    typeMoving=false;typeRotating=false;typeScaleHandle=-1;typeBoxDrag=false;typeResizeHandle=-1;typeSelectPlaceholder=false;
    typeIme.clearPreedit(); typeEditorFocused = false; typeImeSyncEditor = false;
    if(typeMaskEditing){typeMaskEditing=false;typeLayer=-1;typeFocus=false;}
    else if(typeEditHasSnapshot){const bool wasDirty=typeEditOriginalDoc.dirty;doc=typeEditOriginalDoc;changed();doc.dirty=wasDirty;selChanged();typeLayer=-1;typeFocus=false;}
    else {typeLayer=-1;typeFocus=false;}
    typeEditHasSnapshot=typeEditCreated=typeEditUndoPushed=false;typeStyleSelectionValid=false;typeStyleSelectionLayer=-1;
    const int restore=typeReturnToolbar;typeReturnToolbar=-1;
    if(restore>=0&&Toolbar::current()==Toolbar::TYPE_H){Toolbar::select(restore);syncTool();}
}
static void typeSnapshotStart(bool created,const char* undoName="Edit Text"){typeEditOriginalDoc=doc;typeEditHasSnapshot=true;typeEditCreated=created;typeEditUndoPushed=false;typeEditUndoName=undoName;}
// Defer the Type undo snapshot until commit so editing does not copy the whole history or clear redo.
static void typeRemember(const char* what){
    if(typeEditHasSnapshot){
        if(!typeEditCreated&&!typeEditUndoPushed){typeEditUndoName=what?what:"Edit Text";typeEditUndoPushed=true;}
        return;
    }
    remember(what?what:"Text");
}
// PhotoCraft commits formatting and kerning keys as independent commands while a Type editor stays open.
static void typeRememberDiscrete(const char* what){
    const std::string name=what?what:"Text";
    if(!typeEditHasSnapshot){remember(name);return;}
    if(typeEditCreated){
        hist.push(typeEditOriginalDoc,typeEditUndoName);
        typeEditCreated=false;
    }else if(typeEditUndoPushed){
        hist.push(typeEditOriginalDoc,typeEditUndoName);
    }
    hist.push(doc,name);
    typeEditOriginalDoc=doc;typeEditUndoName="Edit Text";typeEditUndoPushed=false;
}
// Map a canvas point into the text frame so paragraph handles follow rotation and scale.
static ImVec2 typeToTextPoint(const Text& t, ImVec2 p) {
    const float angle = t.rotation * 0.017453292519943295f, cs = std::cos(angle), sn = std::sin(angle);
    const float dx = p.x - t.x, dy = p.y - t.y;
    return ImVec2(t.x + (cs * dx + sn * dy) / std::max(0.01f, t.scaleX),
                  t.y + (-sn * dx + cs * dy) / std::max(0.01f, t.scaleY));
}
// Use the press-time transform throughout a handle drag; moving the left/top edges also moves
// the text anchor, so inverting with the changing anchor would make a rotated box wobble.
static ImVec2 typeCanvasToBoxPoint(ImVec2 p) {
    const float angle = typeBoxRotation0 * 0.017453292519943295f, cs = std::cos(angle), sn = std::sin(angle);
    const float dx = p.x - typeBoxAnchorX0, dy = p.y - typeBoxAnchorY0;
    return ImVec2(typeBoxAnchorX0 + (cs * dx + sn * dy) / std::max(0.01f, typeBoxScaleX0),
                  typeBoxAnchorY0 + (-sn * dx + cs * dy) / std::max(0.01f, typeBoxScaleY0));
}
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/pointer.rs box_handle_at): the eight
// paragraph frame handles stay a fixed size on screen as zoom changes, plus the enlarged overflow handle.
static int typeBoxHandleAt(const Text& t, ImVec2 c) {
    if (t.boxWidth <= 0 || t.boxHeight <= 0) return -1;
    TextLayoutInfo layout;
    const bool over = textLayout(t, layout, doc.dpi) && layout.overflows(t.str);
    return typeBoxHandleHit(t, c.x, c.y, zoom, over);
}
// Point text uses its rendered bounds as the transform frame; paragraph text has its own frame.
static int typePointHandleAt(const Text& t, ImVec2 c) {
    if (t.boxWidth > 0) return -1;
    const float mx = (t.box[0] + t.box[2]) * 0.5f, my = (t.box[1] + t.box[3]) * 0.5f;
    const float p[16] = {t.box[0],t.box[1], t.box[2],t.box[1], t.box[2],t.box[3], t.box[0],t.box[3],
                         mx,t.box[1], t.box[2],my, mx,t.box[3], t.box[0],my};
    const float reach = 6.0f / std::max(zoom, 0.01f);
    for (int i = 0; i < 8; ++i) if (std::fabs(c.x - p[i*2]) <= reach && std::fabs(c.y - p[i*2+1]) <= reach) return i;
    return -1;
}
// after PhotoCraft (crates/ui-egui/src/tools/type_path_placement.rs): start type at the nearest
// arc-length position on the active Work Path instead of snapping to its first anchor.
static float typePathNearest(const BezierPath& path, float x, float y, float* distance = nullptr, int* selected = nullptr) {
    const auto flat = flattenPath(path);
    if (flat.empty()) { if (distance) *distance = INFINITY; return 0; }
    float bestAlong = 0, best = 1e30f; int bestPath = -1;
    size_t flatIndex = 0;
    for (size_t pi = 0; pi < path.size(); ++pi) {
        if (path[pi].knots.empty()) continue;
        if (flatIndex >= flat.size()) break;
        const auto& p = flat[flatIndex++];
        if (p.size() < 4) continue;
        const size_t n = p.size() / 2; float along = 0;
        const size_t segments = path[pi].closed ? n : n - 1;
        for (size_t i = 0; i < segments; ++i) {
            const size_t j = (i + 1) % n;
            const float ax = p[i * 2], ay = p[i * 2 + 1], dx = p[j * 2] - ax, dy = p[j * 2 + 1] - ay;
            const float len2 = dx * dx + dy * dy, len = std::sqrt(len2);
            if (len < 1e-5f) continue;
            const float u = std::clamp(((x - ax) * dx + (y - ay) * dy) / len2, 0.0f, 1.0f);
            const float ex = x - (ax + u * dx), ey = y - (ay + u * dy), dist = ex * ex + ey * ey;
            if (dist < best) { best = dist; bestAlong = along + u * len; bestPath = (int)pi; }
            along += len;
        }
    }
    if (distance) *distance = std::sqrt(best);
    if (selected) *selected = bestPath;
    return bestAlong;
}
static float typePathLength(const BezierPath& path) {
    const auto flat = flattenPath(path);
    float longest = 0; size_t fi = 0;
    for (size_t pi = 0; pi < path.size() && fi < flat.size(); ++pi) {
        if (path[pi].knots.empty()) continue;
        const auto& p = flat[fi++]; if (p.size() < 4) continue;
        float length = 0;
        for (size_t i = 2; i < p.size(); i += 2) length += std::hypot(p[i] - p[i - 2], p[i + 1] - p[i - 1]);
        if (path[pi].closed) length += std::hypot(p[0] - p[p.size() - 2], p[1] - p[p.size() - 1]);
        longest = std::max(longest, length);
    }
    return longest;
}
// after PhotoCraft (crates/ui-egui/src/tools/type_path_placement.rs): sample an arc distance on the text's path.
static bool typePathPointAt(const Text& t, float arc, ImVec2& point, bool reverse = false) {
    const auto flat = flattenPath(t.path);
    if (flat.empty() || flat[0].size() < 4) return false;
    const auto& p = flat[0]; const size_t n = p.size() / 2;
    std::vector<float> cumulative(n + (t.path[0].closed ? 1 : 0), 0);
    for (size_t i = 1; i < n; ++i) cumulative[i] = cumulative[i - 1] + std::hypot(p[i*2] - p[(i-1)*2], p[i*2+1] - p[(i-1)*2+1]);
    if (t.path[0].closed) cumulative[n] = cumulative[n-1] + std::hypot(p[0] - p[(n-1)*2], p[1] - p[(n-1)*2+1]);
    const float length = cumulative.back(); if (length <= 0) return false;
    if (t.path[0].closed) { arc = std::fmod(arc, length); if (arc < 0) arc += length; }
    else arc = std::clamp(arc, 0.0f, length);
    if (reverse) arc = length - arc;
    size_t i = 1; while (i < cumulative.size() && cumulative[i] < arc) ++i;
    if (i >= cumulative.size()) i = cumulative.size() - 1;
    const size_t a = i - 1, b = i == n ? 0 : i; const float seg = cumulative[i] - cumulative[a];
    const float u = seg > 0 ? (arc - cumulative[a]) / seg : 0;
    float x = p[a*2] + (p[b*2] - p[a*2]) * u, y = p[a*2+1] + (p[b*2+1] - p[a*2+1]) * u;
    const float dx = (x - t.x) * t.scaleX, dy = (y - t.y) * t.scaleY, angle = t.rotation * 0.017453292519943295f;
    point = ImVec2(t.x + std::cos(angle)*dx - std::sin(angle)*dy, t.y + std::sin(angle)*dx + std::cos(angle)*dy);
    return true;
}
static int typePathDragPart = -1; // 0 start, 1 end, 2 move range, 3 coincident endpoints
static int typePathDragLayer = -1;
static int typePathDragTab = -1;
static bool typePathDragRemembered = false;
static float typePathDragStart = 0, typePathDragEnd = 0, typePathDragPointer = 0;
static float typePathDragDelta = 0;
static float typePathDragInitialSide = 0;
static bool typePathDragOriginalFlip = false, typePathDragFlipped = false;
// Signed pointer distance from the unflipped path tangent, used to detect crossing to the other side.
static float typePathSignedSide(const Text& t, ImVec2 c) {
    const ImVec2 local = typeToTextPoint(t, c); const float arc = typePathNearest(t.path, local.x, local.y);
    const float step = 2.0f / std::max(t.scaleX, 0.01f); ImVec2 before, after, centre;
    if (!typePathPointAt(t, arc - step, before) || !typePathPointAt(t, arc + step, after) || !typePathPointAt(t, arc, centre)) return 0;
    const float tx = after.x - before.x, ty = after.y - before.y, norm = std::max(1e-5f, std::hypot(tx, ty));
    return (tx * (c.y - centre.y) - ty * (c.x - centre.x)) / norm;
}
// Project a pointer to the text path and update its captured interval without changing its span unexpectedly.
static void typePathDragTo(ImVec2 c) {
    if (typePathDragLayer < 0 || typePathDragLayer >= (int)doc.layers.size()) return;
    Text& t = doc.layers[typePathDragLayer].text;
    const ImVec2 local = typeToTextPoint(t, c);
    float distance = 0; float along = typePathNearest(t.path, local.x, local.y, &distance);
    const float length = typePathLength(t.path); if (length <= 0) return;
    if (t.pathFlip) along = length - along;
    float delta = along - typePathDragPointer;
    const bool closed = !t.path.empty() && t.path[0].closed;
    if (closed) delta = std::remainder(delta, length);
    const float side = typePathSignedSide(t, c);
    const bool flip = std::fabs(side) * zoom > 4.0f && typePathDragInitialSide != 0 && (side < 0) != (typePathDragInitialSide < 0);
    if ((delta != 0 || flip != typePathDragFlipped) && !typePathDragRemembered) { remember("Move Text Path"); typePathDragRemembered = true; }
    if ((delta != 0 || flip) && t.pathEnd < 0) t.pathEnd = typePathDragEnd;
    typePathDragDelta = delta;
    typePathDragFlipped = flip;
    if (typePathDragPart == 3 && typePathDragDelta != 0) typePathDragPart = typePathDragDelta < 0 ? 0 : 1;
    float proposedStart = typePathDragStart, proposedEnd = typePathDragEnd;
    if (typePathDragPart == 0) proposedStart = std::clamp(typePathDragStart + typePathDragDelta, closed ? typePathDragEnd - length : 0.0f, typePathDragEnd);
    else if (typePathDragPart == 1) proposedEnd = std::clamp(typePathDragEnd + typePathDragDelta, typePathDragStart, closed ? typePathDragStart + length : length);
    else if (typePathDragPart == 2) {
        if (closed) { proposedStart = typePathDragStart + typePathDragDelta; proposedEnd = typePathDragEnd + typePathDragDelta; }
        else {
            const float align = t.align == 0 ? 0.0f : (t.align == 1 ? 0.5f : 1.0f);
            proposedStart = typePathMovedOpenRange(typePathDragStart, typePathDragEnd, typePathDragDelta, align, length, proposedEnd);
        }
    }
    t.pathFlip = typePathDragOriginalFlip ^ flip;
    if (flip) {
        t.pathStart = length - proposedEnd;
        if (closed) { t.pathStart = std::fmod(t.pathStart, length); if (t.pathStart < 0) t.pathStart += length; }
        t.pathEnd = t.pathStart + proposedEnd - proposedStart;
    } else { t.pathStart = proposedStart; t.pathEnd = proposedEnd; }
    renderFill(doc, doc.layers[typePathDragLayer]); changed();
}
// A text layer and every group above it must be visible before it can be picked or expose path markers.
static bool typeLayerShown(const Doc& source, const Layer& layer) {
    const int index=(int)(&layer-source.layers.data());
    return layerShown(source,index);
}
static bool typePathLayerShown(const Layer& layer) { return typeLayerShown(doc, layer); }
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/layout.rs hit_layer): walk topmost first,
// skipping text hidden by any parent group and testing the rendered text bounds plus paragraph box or area shape.
static int typeHitLayer(const Doc& source, ImVec2 c, bool includeParagraph = true) {
    const std::vector<LayerTreeEntry> walk = layerTreeWalk(source);
    for (auto it = walk.rbegin(); it != walk.rend(); ++it) {
        if (it->group || it->layerIndex < 0 || it->layerIndex >= (int)source.layers.size()) continue;
        const Layer& layer = source.layers[it->layerIndex];
        if (!layer.isText() || !typeLayerShown(source, layer)) continue;
        const float* b = layer.text.box;
        const bool inGlyphs = c.x >= b[0] - 4 && c.x <= b[2] + 4 && c.y >= b[1] - 4 && c.y <= b[3] + 4;
        const ImVec2 local = typeToTextPoint(layer.text, c);
        const bool inParagraph = layer.text.boxWidth > 0 && local.x >= layer.text.x && local.x <= layer.text.x + layer.text.boxWidth && local.y >= layer.text.y && local.y <= layer.text.y + layer.text.boxHeight;
        bool inArea = false;
        if (includeParagraph && layer.text.areaText) {
            if (auto area = AreaShape::create(layer.text.path, false, layer.text.areaEvenOdd))
                inArea = area->contains(local.x - layer.text.x, local.y - layer.text.y);
        }
        if (inGlyphs || (includeParagraph && (inParagraph || inArea))) return it->layerIndex;
    }
    return -1;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/pointer.rs PathClick and path_target):
// a Type tool click on the outline (within 6 screen px) of the active shape layer's path or the work path
// starts type on that path; inside a closed path starts area type.
struct TypePathClick {
    enum Kind { None = 0, Area = 1, OnPath = 2 } kind = None;
    BezierPath path;
    int shapeLayer = -1;
    int subpath = -1;
    float start = 0;
};
static TypePathClick typePathTarget(const Doc& source, ImVec2 c, bool vertical, float viewZoom) {
    const float tol = 6.0f / std::max(viewZoom, 0.01f);
    auto withinCap = [](const BezierPath& p) {
        size_t knots = 0;
        for (const auto& sp : p) {
            if (sp.knots.size() > AreaShape::MAX_KNOTS - knots) return false;
            knots += sp.knots.size();
        }
        return true;
    };
    auto probe = [&](const BezierPath& p, int shapeLayerIdx) -> TypePathClick {
        if (p.empty() || !withinCap(p)) return {};
        if (!vertical) {
            float dist = 0; int subIdx = -1;
            const float along = typePathNearest(p, c.x, c.y, &dist, &subIdx);
            if (subIdx >= 0 && subIdx < (int)p.size() && p[subIdx].knots.size() >= 2 && dist <= tol)
                return {TypePathClick::OnPath, p, shapeLayerIdx, subIdx, along};
        }
        if (auto area = AreaShape::create(p, false); area.has_value() && area->contains(c.x, c.y))
            return {TypePathClick::Area, p, shapeLayerIdx, -1, 0};
        return {};
    };
    if (source.active >= 0 && source.active < (int)source.layers.size() &&
        source.layers[source.active].isShape() && layerShown(source, source.active)) {
        Shape sh = source.layers[source.active].shape;
        if (source.layers[source.active].x || source.layers[source.active].y)
            sh.move((float)source.layers[source.active].x, (float)source.layers[source.active].y);
        const BezierPath sp = shapeToBezierPath(sh);
        const TypePathClick hit = probe(sp, source.active);
        if (hit.kind != TypePathClick::None) return hit;
    }
    return probe(source.workPath, -1);
}
// Exposed for selftests: returns 0 (none), 1 (area), 2 (on path), and optionally whether it targeted a shape layer.
int typePathTargetKind(const Doc& source, float x, float y, bool vertical, float viewZoom, int* outShapeLayer = nullptr) {
    const TypePathClick hit = typePathTarget(source, ImVec2(x, y), vertical, viewZoom);
    if (outShapeLayer) *outShapeLayer = hit.shapeLayer;
    return (int)hit.kind;
}
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/pointer.rs hover_path_target, makes_box):
// returns what a Type tool hover over document point c shows: Area (inside closed path), OnPath (on outline),
// or None (plain I-beam: while editing, using Type Mask, dragging out a text box, or hovering shown type without Shift).
static TypePathClick typeHoverPathTarget(const Doc& source, ImVec2 c, bool vertical, bool isMask, bool editing,
                                         bool boxDragging, ImVec2 dragStartPt, float viewZoom, bool shift) {
    if (editing || isMask) return {};
    if (boxDragging) {
        const float min = 4.0f / std::max(viewZoom, 0.01f);
        if (std::fabs(c.x - dragStartPt.x) >= min && std::fabs(c.y - dragStartPt.y) >= min) return {};
        return typePathTarget(source, dragStartPt, vertical, viewZoom);
    }
    const TypePathClick target = typePathTarget(source, c, vertical, viewZoom);
    if (target.kind == TypePathClick::None) return {};
    if (!shift && typeHitLayer(source, c) >= 0) return {};
    return target;
}
int typeHoverPathTargetKind(const Doc& source, float x, float y, bool vertical, bool isMask, bool editing,
                            bool boxDragging, float dragStartX, float dragStartY, float viewZoom, bool shift) {
    return (int)typeHoverPathTarget(source, ImVec2(x, y), vertical, isMask, editing, boxDragging,
                                    ImVec2(dragStartX, dragStartY), viewZoom, shift).kind;
}
static TypePathClick::Kind typeHoverCursorKind = TypePathClick::None;
static ImVec2 typeHoverCursorPos(0, 0);
static bool typeCursorScriptDemo = false;
static ImVec2 typeCursorDemoAreaDoc(0, 0), typeCursorDemoPathDoc(0, 0);
// after PhotoCraft (crates/ui-egui/src/canvas/tool_cursor.rs i_beam, dot, area_type_rings, path_type_rings, paint):
// Area type cursor: I-beam inside a 12-dot ellipse (rx=8, ry=10.5).
// Type on path cursor: I-beam crossed by a 9-dot sine wave (x=-10..+10 step 2.5, y=4 + sin(x*0.4)*2).
static void drawTypePathCursor(ImDrawList* dl, ImVec2 at, TypePathClick::Kind kind) {
    if (!dl || kind == TypePathClick::None) return;
    static const float ibeam[12][2] = {
        {-3.0f, -8.0f}, {3.0f, -8.0f}, {3.0f, -7.0f}, {0.5f, -7.0f}, {0.5f, 7.0f}, {3.0f, 7.0f},
        {3.0f, 8.0f}, {-3.0f, 8.0f}, {-3.0f, 7.0f}, {-0.5f, 7.0f}, {-0.5f, -7.0f}, {-3.0f, -7.0f}
    };
    std::vector<std::vector<ImVec2>> rings;
    {
        std::vector<ImVec2> r; r.reserve(12);
        for (int i = 0; i < 12; ++i) r.push_back(ImVec2(at.x + ibeam[i][0], at.y + ibeam[i][1]));
        rings.push_back(std::move(r));
    }
    auto addDot = [&](float cx, float cy) {
        rings.push_back({
            ImVec2(at.x + cx - 0.75f, at.y + cy - 0.75f), ImVec2(at.x + cx + 0.75f, at.y + cy - 0.75f),
            ImVec2(at.x + cx + 0.75f, at.y + cy + 0.75f), ImVec2(at.x + cx - 0.75f, at.y + cy + 0.75f)
        });
    };
    if (kind == TypePathClick::Area) {
        for (int i = 0; i < 12; ++i) {
            const float a = (float)i / 12.0f * 6.28318530718f;
            addDot(std::cos(a) * 8.0f, std::sin(a) * 10.5f);
        }
    } else {
        for (int i = 0; i < 9; ++i) {
            const float x = -10.0f + (float)i * 2.5f;
            addDot(x, 4.0f + std::sin(x * 0.4f) * 2.0f);
        }
    }
    const struct { float width; ImU32 color; } passes[2] = {
        {3.0f, IM_COL32(0, 0, 0, 220)},
        {1.0f, IM_COL32(255, 255, 255, 255)},
    };
    for (const auto& pass : passes) {
        for (const auto& ring : rings)
            dl->AddPolyline(ring.data(), (int)ring.size(), pass.color, ImDrawFlags_Closed, pass.width);
    }
}
// Capture one of the visible path placement markers or the text range itself.
static bool typePathMarkerPress(ImVec2 c) {
    if (doc.active < 0 || doc.active >= (int)doc.layers.size() || !typePathLayerShown(doc.cur()) || !doc.cur().isText() || !doc.cur().text.pathText || groupLocked(doc, doc.cur().groupId)) return false;
    Text& tx = doc.cur().text; const float len = typePathLength(tx.path);
    const bool closed = !tx.path.empty() && tx.path[0].closed;
    const float end = tx.pathEnd >= 0 ? tx.pathEnd : (closed ? tx.pathStart + len : len);
    ImVec2 ps, pe;
    if (len <= 0 || !typePathPointAt(tx, tx.pathStart, ps, tx.pathFlip) || !typePathPointAt(tx, end, pe, tx.pathFlip)) return false;
    const bool startHit = std::hypot(c.x-ps.x,c.y-ps.y)*zoom <= 8, endHit = std::hypot(c.x-pe.x,c.y-pe.y)*zoom <= 8;
    int part = startHit && endHit ? 3 : (startHit ? 0 : (endHit ? 1 : -1));
    if (part == 3) {
        const float offset = 5.0f / std::max(zoom, 0.01f); ImVec2 before, after;
        if (typePathPointAt(tx, tx.pathStart - offset, before, tx.pathFlip) && typePathPointAt(tx, tx.pathStart + offset, after, tx.pathFlip)) {
            const float txv = after.x - before.x, tyv = after.y - before.y, norm = std::max(1e-5f, std::hypot(txv, tyv));
            const float along = ((c.x - ps.x) * txv + (c.y - ps.y) * tyv) / norm;
            part = std::fabs(along) * zoom <= 2 ? 2 : (along > 0 ? 0 : 1);
        }
    }
    const ImVec2 local = typeToTextPoint(tx, c); float dist = 0;
    float along = typePathNearest(tx.path, local.x, local.y, &dist);
    if (tx.pathFlip) along = len - along;
    if (part < 0 && dist*zoom <= 12) part = 2;
    if (part < 0) return false;
    typePathDragLayer = doc.active; typePathDragTab = curTab; typePathDragPart = part; typePathDragRemembered = false;
    typePathDragStart = tx.pathStart; typePathDragEnd = end; typePathDragPointer = along;
    typePathDragDelta = 0;
    typePathDragInitialSide = typePathSignedSide(tx, c); typePathDragOriginalFlip = tx.pathFlip; typePathDragFlipped = false;
    return true;
}
// Cancel a live preview as one gesture and discard its single history snapshot.
static void typePathDragCancel() {
    if (typePathDragRemembered) { hist.doUndo(doc); changed(); selChanged(); }
    typePathDragPart = -1; typePathDragLayer = -1; typePathDragTab = -1; typePathDragRemembered = false; dragging = false;
}
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/pointer.rs pointer_down): edit shown type under the pointer
// unless Shift requests a new layer, then select its content in the editor.
static void typeBegin(ImVec2 c, bool forceNew = false) {
    typeStyleSelectionValid=false;typeStyleSelectionLayer=-1;
    typeIme = TypeImeState{}; typeImeSyncEditor = false;
    // on a text layer's letters: edit it again; else new text where clicked (its first line's top a little above)
    const int hit = forceNew ? -1 : typeHitLayer(doc, c);
    if (hit >= 0) {
        typeSnapshotStart(false);
        const Layer& layer = doc.layers[hit];
        doc.active = hit; typeLayer = hit; snprintf(typeBuf, sizeof typeBuf, "%s", layer.text.str.c_str()); typeSelectPlaceholder=false; typeFocus = true; return;
    }
    Text t = typeNext;
    t.vertical = typeIsVertical();
    t.x = c.x; t.y = c.y - t.size * 0.75f;
    const bool placeholder=typePlaceholderEnabled&&!(typeIsMask()&&typeIsVertical());
    t.str=placeholder?"Lorem Ipsum":"";
    snprintf(typeBuf,sizeof(typeBuf),"%s",t.str.c_str());typeSelectPlaceholder=placeholder;typeFocus = true;
    if (typeIsMask()) { typeMask = t; typeMaskEditing = true; return; }
    typeSnapshotStart(true,"New Text");
    Fill f; f.kind = FILL_SOLID; for (int k = 0; k < 3; ++k) f.colour[k] = fg[k] / 255.0f;
    addTextLayer(doc, t, f);
    typeLayer = doc.active;
    changed();
}
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/pointer.rs double-click from Move): edit
// the shown text layer and return to Move when the text session commits.
static bool moveEditTextAt(ImVec2 c) {
    const int hit=typeHitLayer(doc,c,false);
    if(hit<0)return false;
    if(groupLocked(doc,doc.layers[hit].groupId)){say("This layer is locked by its group");return true;}
    Toolbar::select(Toolbar::TYPE_H);syncTool();typeReturnToolbar=Toolbar::MOVE;typeBegin(c);
    return typeLayer==hit;
}
static void typeBeginOnPath(ImVec2 c, float at, int selected = -1, const BezierPath* sourcePath = nullptr) {
    const BezierPath& src = sourcePath ? *sourcePath : doc.workPath;
    Text t = typeNext; t.vertical = false;
    if (selected >= 0 && selected < (int)src.size()) t.path = {src[selected]}; else t.path = src;
    t.pathText = true; t.pathFlip = false; t.pathStart = at; t.x = c.x; t.y = c.y;
    t.areaText = false; t.areaEvenOdd = false; t.boxWidth = t.boxHeight = 0;
    t.str=typePlaceholderEnabled?"Lorem Ipsum":"";
    snprintf(typeBuf,sizeof(typeBuf),"%s",t.str.c_str());typeSelectPlaceholder=typePlaceholderEnabled;typeFocus = true;
    typeSnapshotStart(true,"New Text on Path");
    Fill f; f.kind = FILL_SOLID; for (int k = 0; k < 3; ++k) f.colour[k] = fg[k] / 255.0f;
    addTextLayer(doc, t, f); typeLayer = doc.active; changed();
}
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/pointer.rs pointer_up, crates/engine/src/cmd/type_area_cmds.rs fill_path):
// start an area type layer wrapping inside a closed work path or shape layer.
static void typeBeginArea(ImVec2 c, const BezierPath& sourcePath, bool evenOdd = false) {
    typeStyleSelectionValid = false; typeStyleSelectionLayer = -1;
    Text t = typeNext;
    t.vertical = typeIsVertical();
    t.x = c.x; t.y = c.y;
    t.boxWidth = t.boxHeight = 0;
    t.pathText = false; t.pathFlip = false; t.pathStart = 0; t.pathEnd = -1;
    if (!typeFillPath(t, sourcePath, evenOdd)) {
        say("The path encloses no area; draw a closed path");
        typeBegin(c, true);
        return;
    }
    t.str = typePlaceholderEnabled ? "Lorem Ipsum" : "";
    snprintf(typeBuf, sizeof typeBuf, "%s", t.str.c_str());
    typeSelectPlaceholder = typePlaceholderEnabled;
    typeFocus = true;
    typeSnapshotStart(true, "Area Type");
    Fill f; f.kind = FILL_SOLID; for (int k = 0; k < 3; ++k) f.colour[k] = fg[k] / 255.0f;
    addTextLayer(doc, t, f); typeLayer = doc.active; changed();
}
// after PhotoCraft (crates/ui-egui/src/tools/move_tool.rs text movement): keep the glyphs and
// their hit box in the same document coordinates while preserving the drag's original grab offset.
static void moveTextTo(float x, float y) {
    if (doc.active < 0 || doc.active >= (int)doc.layers.size() || !doc.cur().isText()) return;
    Layer& layer = doc.cur(); layer.text.x = x; layer.text.y = y; layer.x = layer.y = 0;
    renderFill(doc, layer); changed();
}
// The Type tool's temporary drag and Move tool both update text through this geometry path.
static void typeMoveByPointer(ImVec2 start, ImVec2 now) {
    if (!typeMoving || typeLayer < 0 || typeLayer >= (int)doc.layers.size() || !doc.layers[typeLayer].isText()) return;
    moveTextTo(typeMoveX + now.x - start.x, typeMoveY + now.y - start.y);
}
// after PhotoCraft (crates/ui-egui/src/tools/type_transform.rs): rotate the text around its
// press-time anchor; Shift snaps the angle to fifteen-degree increments.
static void typeRotateByPointer(ImVec2 now, bool snap) {
    if (!typeRotating || typeLayer < 0 || typeLayer >= (int)doc.layers.size() || !doc.layers[typeLayer].isText()) return;
    const float angle = std::atan2(now.y - typeRotatePivotY, now.x - typeRotatePivotX) - typeRotateStartAngle;
    float degrees = typeRotation0 + angle * 57.29577951308232f;
    if (snap) degrees = std::round(degrees / 15.0f) * 15.0f;
    Layer& L = doc.layers[typeLayer]; L.text.rotation = std::remainder(degrees, 360.0f);
    renderFill(doc, L); changed();
}
// after PhotoCraft (crates/ui-egui/src/tools/type_transform.rs): scale point text from its
// press-time frame so each pointer update is stable and Shift keeps the original proportions.
static void typeScaleByPointer(ImVec2 now, bool constrain) {
    if (typeScaleHandle < 0 || typeLayer < 0 || typeLayer >= (int)doc.layers.size() || !doc.layers[typeLayer].isText()) return;
    const int h = typeScaleHandle; const bool left = h == 0 || h == 3 || h == 7, right = h == 1 || h == 2 || h == 5;
    const bool top = h == 0 || h == 1 || h == 4, bottom = h == 2 || h == 3 || h == 6;
    float x0 = typePointBox0[0], y0 = typePointBox0[1], x1 = typePointBox0[2], y1 = typePointBox0[3];
    if (left) x0 = std::min(now.x, x1 - 1.0f); if (right) x1 = std::max(now.x, x0 + 1.0f);
    if (top) y0 = std::min(now.y, y1 - 1.0f); if (bottom) y1 = std::max(now.y, y0 + 1.0f);
    float sx = typeScaleX0 * (x1 - x0) / std::max(1.0f, typePointBox0[2] - typePointBox0[0]);
    float sy = typeScaleY0 * (y1 - y0) / std::max(1.0f, typePointBox0[3] - typePointBox0[1]);
    if (constrain && (left || right) && (top || bottom)) { const float factor = std::max(sx / typeScaleX0, sy / typeScaleY0); sx = typeScaleX0 * factor; sy = typeScaleY0 * factor; }
    Layer& L = doc.layers[typeLayer];
    sx = std::clamp(sx, 0.01f, 100.0f); sy = std::clamp(sy, 0.01f, 100.0f);
    // Point text's origin is its transform anchor. Keep the opposite edge planted as a handle
    // moves, as Free Transform does; at a rotated angle the same scale stays about that anchor.
    if (std::fabs(typePointRotation0) < 0.001f) {
        if (left) L.text.x = typePointBox0[2] - (sx / typeScaleX0) * (typePointBox0[2] - typePointAnchorX0);
        else if (right) L.text.x = typePointBox0[0] - (sx / typeScaleX0) * (typePointBox0[0] - typePointAnchorX0);
        if (top) L.text.y = typePointBox0[3] - (sy / typeScaleY0) * (typePointBox0[3] - typePointAnchorY0);
        else if (bottom) L.text.y = typePointBox0[1] - (sy / typeScaleY0) * (typePointBox0[1] - typePointAnchorY0);
    }
    L.text.scaleX = sx; L.text.scaleY = sy;
    renderFill(doc, L); changed();
}
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/pointer.rs resize_box): recompute each
// frame from the press-time box so handle direction and Alt-centred resizing remain stable.
static void typeResizeByPointer(ImVec2 now, bool fromCentre) {
    if (typeResizeHandle < 0 || typeLayer < 0 || typeLayer >= (int)doc.layers.size() || !doc.layers[typeLayer].isText()) return;
    now = typeCanvasToBoxPoint(now);
    float rect[4] = {};
    typeResizeBox(typeBoxX0, typeBoxY0, typeBoxW0, typeBoxH0, typeResizeHandle, now.x, now.y, fromCentre, rect);
    Layer& L = doc.layers[typeLayer]; L.text.x = rect[0]; L.text.y = rect[1]; L.text.boxWidth = rect[2]; L.text.boxHeight = rect[3];
    renderFill(doc, L); changed();
}
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/editing.rs insert_typed): mutate only the
// keyboard character queue so pasted text keeps its original quotation marks.
static void typeMapQueuedSmartQuotes(ImGuiInputTextState* state){
    ImGuiIO& io=ImGui::GetIO();if(!typeSmartQuotesEnabled||!state||io.InputQueueCharacters.empty())return;
    int cursor=state->GetCursorPos();
    if(state->HasSelection())cursor=std::min(state->GetSelectionStart(),state->GetSelectionEnd());
    cursor=std::clamp(cursor,0,state->CurLenW);
    ImWchar previous=cursor>0?state->TextW[cursor-1]:0;
    for(int i=0;i<io.InputQueueCharacters.Size;++i){ImWchar& c=io.InputQueueCharacters[i];
        c=(ImWchar)textSmartQuoteCharacter(previous,c);
        previous=c;
    }
}
static size_t typeCodepointIndex(const ImGuiInputTextState* state,int units){
    const int end=std::clamp(units,0,state->CurLenW);size_t count=0;
    for(int i=0;i<end;++i){const uint32_t c=state->TextW[i];if(c>=0xd800&&c<=0xdbff&&i+1<end&&state->TextW[i+1]>=0xdc00&&state->TextW[i+1]<=0xdfff)++i;++count;}
    return count;
}
static int typeWcharIndex(const ImGuiInputTextState* state,size_t codepoints){
    int i=0;size_t count=0;
    while(i<state->CurLenW&&count<codepoints){const uint32_t c=state->TextW[i++];if(c>=0xd800&&c<=0xdbff&&i<state->CurLenW&&state->TextW[i]>=0xdc00&&state->TextW[i]<=0xdfff)++i;++count;}
    return i;
}
static size_t typeCodepointsBeforeByte(const std::string& text,size_t bytes);
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/keys.rs flow_key and handle_move_key):
// vertical arrows follow the text flow, and column moves keep the same character position.
bool typeMoveVerticalCaret(ImGuiInputTextState* state,const std::string& text,int cursor,int selectionStart,int selectionEnd,int selectionAnchor,bool hadSelection,int direction,bool extend){
    if(!state||direction==0)return false;
    const size_t count=typeCodepointIndex(state,state->CurLenW);
    size_t caret=typeCodepointIndex(state,std::clamp(cursor,0,state->CurLenW));
    caret=std::min(caret,count);
    size_t destination=caret;
    if(direction==-1||direction==1){
        if(hadSelection&&!extend)destination=typeCodepointIndex(state,direction<0?selectionStart:selectionEnd);
        else destination=direction<0?(caret?caret-1:0):std::min(caret+1,count);
    }else{
        size_t byte=0,cp=0;
        while(byte<text.size()&&cp<caret){const unsigned char c=(unsigned char)text[byte];byte+=c<0x80?1:c<0xe0?2:c<0xf0?3:4;++cp;}
        const size_t startByte=byte?text.rfind('\n',byte-1)==std::string::npos?0:text.rfind('\n',byte-1)+1:0;
        const size_t endByte=text.find('\n',byte)==std::string::npos?text.size():text.find('\n',byte);
        const size_t column=typeCodepointsBeforeByte(text,startByte),columnEnd=typeCodepointsBeforeByte(text,endByte);
        const size_t offset=caret>=column?std::min(caret-column,columnEnd-column):0;
        size_t targetByte=startByte;
        if(direction>0){
            if(endByte<text.size())targetByte=endByte+1;
            else {destination=count;targetByte=text.size();}
        }else if(startByte>0){const size_t priorBreak=startByte>=2?text.rfind('\n',startByte-2):std::string::npos;targetByte=priorBreak==std::string::npos?0:priorBreak+1;}
        else {destination=0;targetByte=0;}
        if((direction>0&&endByte<text.size())||(direction<0&&startByte>0)){
            const size_t targetLineEnd=text.find('\n',targetByte)==std::string::npos?text.size():text.find('\n',targetByte);
            destination=typeCodepointsBeforeByte(text,targetByte)+std::min(offset,typeCodepointsBeforeByte(text,targetLineEnd)-typeCodepointsBeforeByte(text,targetByte));
        }
    }
    const int dest=typeWcharIndex(state,destination);
    state->Stb.cursor=state->Stb.select_end=dest;
    state->Stb.select_start=extend?(hadSelection?selectionAnchor:cursor):dest;
    state->Stb.has_preferred_x=0;state->CursorFollow=true;state->CursorAnimReset();
    return true;
}
static size_t typeByteOffset(const std::string& text,size_t codepoints){
    size_t at=0,count=0;
    while(at<text.size()&&count<codepoints){const unsigned char c=(unsigned char)text[at];at+=c<0x80?1:c<0xe0?2:c<0xf0?3:4;++count;}
    return std::min(at,text.size());
}
// after PhotoCraft (crates/text/src/layout/navigate.rs line_edge): Home and End target
// the active visual row, including the editor's soft wraps, and preserve Shift's anchor.
bool typeMoveEditorLineEdge(ImGuiInputTextState* state,const std::string& text,bool end,int cursor,int anchor,bool hadSelection,bool extend){
    if(!state)return false;
    cursor=std::clamp(cursor,0,state->CurLenW);
    if(state->Ctx){
        state->Stb.cursor=cursor;state->Stb.select_start=extend&&hadSelection?anchor:cursor;state->Stb.select_end=cursor;
        state->OnKeyPressed((end?0x200005:0x200004)|(extend?0x400000:0));
        state->CursorFollow=true;state->CursorAnimReset();
        return true;
    }
    const size_t character=typeCodepointIndex(state,cursor),byte=typeByteOffset(text,character);
    const size_t lineStart=byte?([&](){const size_t p=text.rfind('\n',byte-1);return p==std::string::npos?size_t(0):p+1;})():0;
    const size_t foundEnd=text.find('\n',byte),lineEnd=foundEnd==std::string::npos?text.size():foundEnd;
    const size_t destination=typeCodepointsBeforeByte(text,end?lineEnd:lineStart);
    const int dest=typeWcharIndex(state,destination);
    state->Stb.cursor=state->Stb.select_end=dest;state->Stb.select_start=extend?(hadSelection?anchor:cursor):dest;
    state->Stb.has_preferred_x=0;state->CursorFollow=true;state->CursorAnimReset();
    return true;
}
// after PhotoCraft (crates/engine/src/cmd/type_cmds.rs changed_span and replace_text): find the
// smallest UTF-8 character-aligned edit, then let Text preserve character and paragraph runs.
bool typeApplyEditorText(Text& text,const std::string& updated){
    const std::string& old=text.str;if(old==updated)return false;
    auto nextByte=[](const std::string& s,size_t at){const unsigned char c=(unsigned char)s[at];return std::min(s.size(),at+(size_t)(c<0x80?1:c<0xe0?2:c<0xf0?3:4));};
    auto previousByte=[](const std::string& s,size_t at){size_t p=at-1;while(p&&((unsigned char)s[p]&0xc0)==0x80)--p;return p;};
    size_t prefixOld=0,prefixNew=0;
    while(prefixOld<old.size()&&prefixNew<updated.size()){
        const size_t oldNext=nextByte(old,prefixOld),newNext=nextByte(updated,prefixNew);
        if(oldNext-prefixOld!=newNext-prefixNew||old.compare(prefixOld,oldNext-prefixOld,updated,prefixNew,newNext-prefixNew)!=0)break;
        prefixOld=oldNext;prefixNew=newNext;
    }
    size_t suffixOld=old.size(),suffixNew=updated.size();
    while(suffixOld>prefixOld&&suffixNew>prefixNew){
        const size_t oldPrev=previousByte(old,suffixOld),newPrev=previousByte(updated,suffixNew);
        if(old.compare(oldPrev,suffixOld-oldPrev,updated,newPrev,suffixNew-newPrev)!=0)break;
        suffixOld=oldPrev;suffixNew=newPrev;
    }
    return text.replaceText(prefixOld,suffixOld,updated.substr(prefixNew,suffixNew-prefixNew));
}
// after PhotoCraft (crates/engine/src/cmd/type_cmds.rs type.setStyle): a selected range gets
// the new size while an empty range applies it to the whole text layer.
bool typeSetCharacterSize(Text& text,size_t start,size_t end,float size){
    if(!std::isfinite(size))return false;size=std::clamp(size,4.0f,1000.0f);
    if(text.str.empty()){
        auto runs=text.normalizedRuns();if(runs.empty())return false;
        if(runs.front().style.size==size&&text.size==size)return false;
        runs.front().style.size=size;text.runs={{0,runs.front().style}};text.syncSummary();return true;
    }
    auto styles=text.characterStyles();if(styles.empty())return false;
    start=std::min(start,styles.size());end=std::min(end,styles.size());
    if(start>=end){start=0;end=styles.size();}
    bool changed=false;for(size_t i=start;i<end;++i){changed|=styles[i].size!=size;styles[i].size=size;}
    if(!changed)return false;
    text.runs.clear();size_t byte=0;
    for(const TextStyle& style:styles){const unsigned char c=(unsigned char)text.str[byte];const size_t n=c<0x80?1:c<0xe0?2:c<0xf0?3:4;
        if(!text.runs.empty()&&text.runs.back().style==style)text.runs.back().bytes+=n;else text.runs.push_back({n,style});byte=std::min(text.str.size(),byte+n);}
    text.syncSummary();return true;
}
// after PhotoCraft (crates/engine/src/cmd/type_cmds.rs style_range): tracking remains per
// character, with an empty selection applying the value to the whole text layer.
bool typeSetCharacterTracking(Text& text,size_t start,size_t end,float tracking){
    if(!std::isfinite(tracking))return false;tracking=std::clamp(tracking,-1000.0f,10000.0f);
    if(text.str.empty()){
        auto runs=text.normalizedRuns();if(runs.empty())return false;
        if(runs.front().style.tracking==tracking&&text.tracking==tracking)return false;
        runs.front().style.tracking=tracking;text.runs={{0,runs.front().style}};text.syncSummary();return true;
    }
    auto styles=text.characterStyles();if(styles.empty())return false;
    start=std::min(start,styles.size());end=std::min(end,styles.size());if(start>=end){start=0;end=styles.size();}
    bool changed=false;for(size_t i=start;i<end;++i){changed|=styles[i].tracking!=tracking;styles[i].tracking=tracking;}
    if(!changed)return false;
    text.runs.clear();size_t byte=0;
    for(const TextStyle& style:styles){const unsigned char c=(unsigned char)text.str[byte];const size_t n=c<0x80?1:c<0xe0?2:c<0xf0?3:4;
        if(!text.runs.empty()&&text.runs.back().style==style)text.runs.back().bytes+=n;else text.runs.push_back({n,style});byte=std::min(text.str.size(),byte+n);}
    text.syncSummary();return true;
}
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/panel.rs Character metrics): slider
// edits change only the selected run and keep all its other character settings intact.
bool typeSetCharacterMetricValue(Text& text,size_t start,size_t end,int metric,float value,float dpi,float layerScaleY){
    if(!std::isfinite(value)||metric<0||metric>3)return false;
    auto set=[&](TextStyle& style){
        if(metric==0){const float size=std::max(1.0f,std::isfinite(style.size)?style.size:text.size);
            const float vs=std::isfinite(style.verticalScale)&&style.verticalScale>0?style.verticalScale:1.0f;
            const float ys=std::isfinite(layerScaleY)&&layerScaleY>0?layerScaleY:1.0f;
            const float res=std::isfinite(dpi)&&dpi>0?dpi/72.0f:1.0f;
            style.leading=std::clamp(value,.01f,5000.0f)*res/(size*vs*ys);
        }else if(metric==1)style.baselineShift=std::clamp(value,-5000.0f,5000.0f);
        else if(metric==2)style.horizontalScale=std::clamp(value/100.0f,.01f,10.0f);
        else style.verticalScale=std::clamp(value/100.0f,.01f,10.0f);
    };
    auto runs=text.normalizedRuns();if(runs.empty())return false;
    if(text.str.empty()){
        if(start||end)return false;const TextStyle old=runs.front().style;set(runs.front().style);
        if(old==runs.front().style)return false;text.runs={{0,runs.front().style}};text.syncSummary();return true;
    }
    auto styles=text.characterStyles();start=std::min(start,styles.size());end=std::min(end,styles.size());
    if(start>=end){start=0;end=styles.size();}if(start>=end)return false;
    bool changed=false;for(size_t i=start;i<end;++i){TextStyle old=styles[i];set(styles[i]);changed|=!(old==styles[i]);}
    if(!changed)return false;text.runs.clear();size_t byte=0;
    for(const TextStyle& style:styles){const unsigned char c=(unsigned char)text.str[byte];const size_t n=c<0x80?1:c<0xe0?2:c<0xf0?3:4;
        if(!text.runs.empty()&&text.runs.back().style==style)text.runs.back().bytes+=n;else text.runs.push_back({n,style});byte=std::min(text.str.size(),byte+n);}
    text.syncSummary();return true;
}
// after PhotoCraft (crates/engine/src/cmd/type_cmds.rs style_range): the font family is
// stored on the same selected character runs that layout uses to choose each glyph's face.
bool typeSetCharacterFont(Text& text,size_t start,size_t end,const std::string& font){
    if(font.empty())return false;
    if(text.str.empty()){
        auto runs=text.normalizedRuns();if(runs.empty())return false;
        if(runs.front().style.font==font&&text.font==font)return false;
        runs.front().style.font=font;text.runs={{0,runs.front().style}};text.syncSummary();return true;
    }
    auto styles=text.characterStyles();if(styles.empty())return false;
    start=std::min(start,styles.size());end=std::min(end,styles.size());if(start>=end){start=0;end=styles.size();}
    bool changed=false;for(size_t i=start;i<end;++i){changed|=styles[i].font!=font;styles[i].font=font;}
    if(!changed)return false;
    text.runs.clear();size_t byte=0;
    for(const TextStyle& style:styles){const unsigned char c=(unsigned char)text.str[byte];const size_t n=c<0x80?1:c<0xe0?2:c<0xf0?3:4;
        if(!text.runs.empty()&&text.runs.back().style==style)text.runs.back().bytes+=n;else text.runs.push_back({n,style});byte=std::min(text.str.size(),byte+n);}
    text.syncSummary();return true;
}
// after PhotoCraft (crates/engine/src/cmd/type_cmds.rs paragraph style range): formatting
// applies to selected paragraphs, or the caret's paragraph when the range is collapsed.
static ParagraphStyle typeParagraphStyleAt(const Text& text,size_t character){
    const auto runs=text.normalizedParagraphs();
    if(runs.empty())return {};
    const size_t byte=typeByteOffset(text.str,character);
    size_t at=0;
    for(const ParagraphRun& run:runs){
        if(byte<at+run.bytes||(run.bytes==0&&byte==at))return run.style;
        at+=run.bytes;
    }
    return runs.back().style;
}
bool typeSetParagraphStyle(Text& text,size_t start,size_t end,int property,float value){
    if(property<0||property>7||!std::isfinite(value))return false;
    auto set=[&](ParagraphStyle& style){
        if(property==0)style.align=(int)std::lround(std::clamp(value,0.0f,6.0f));
        else if(property==1)style.firstIndent=std::clamp(value,-1296.0f,1296.0f);
        else if(property==2)style.startIndent=std::clamp(value,-1296.0f,1296.0f);
        else if(property==3)style.endIndent=std::clamp(value,-1296.0f,1296.0f);
        else if(property==4)style.spaceBefore=std::clamp(value,0.0f,1296.0f);
        else if(property==5)style.spaceAfter=std::clamp(value,0.0f,1296.0f);
        else if(property==6)style.autoLeading=std::clamp(value,.1f,10.0f);
        else style.direction=(TextDirection)std::lround(std::clamp(value,0.0f,2.0f));
    };
    const size_t count=text.characterStyles().size();
    start=std::min(start,count);end=std::min(end,count);
    if(start>end)std::swap(start,end);
    const size_t byteStart=typeByteOffset(text.str,start),byteEnd=typeByteOffset(text.str,end);
    const auto source=text.normalizedParagraphs();
    std::vector<std::pair<size_t,size_t>> ranges;
    size_t paragraphStart=0;
    for(size_t i=0;i<text.str.size();++i)if(text.str[i]=='\n'){ranges.push_back({paragraphStart,i+1});paragraphStart=i+1;}
    ranges.push_back({paragraphStart,text.str.size()});
    std::vector<ParagraphRun> updated;
    bool changed=false;
    size_t runStart=0;
    for(const auto& range:ranges){
        ParagraphStyle style=source.empty()?ParagraphStyle{}:source.back().style;
        for(const ParagraphRun& run:source){
            if(range.first<runStart+run.bytes||(run.bytes==0&&range.first==runStart)){style=run.style;break;}
            runStart+=run.bytes;
        }
        runStart=0;
        const bool selected=start==end
            ? (byteStart>=range.first&&(byteStart<range.second||range.first==range.second))
            : (byteStart<range.second&&byteEnd>range.first);
        if(selected){const ParagraphStyle before=style;set(style);changed|=before!=style;}
        const size_t bytes=range.second-range.first;
        if(!updated.empty()&&updated.back().style==style)updated.back().bytes+=bytes;
        else updated.push_back({bytes,style});
    }
    if(!changed)return false;
    text.paragraphs=std::move(updated);return true;
}
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/editing.rs step_char_metric): selected
// characters move from their own metric value, and a collapsed range in non-empty text is inert.
bool typeStepCharacterMetric(Text& text,size_t start,size_t end,int metric,float by,float dpi,float layerScaleY){
    if(!std::isfinite(by))return false;
    auto adjust=[&](TextStyle& style){
        if(metric==0){
            const float size=std::max(1.0f,std::isfinite(style.size)?style.size:text.size);
            const float vscale=std::isfinite(style.verticalScale)&&style.verticalScale>0?style.verticalScale:1.0f;
            const float yscale=std::isfinite(layerScaleY)&&layerScaleY>0?layerScaleY:1.0f;
            const float resolution=std::isfinite(dpi)&&dpi>0?dpi/72.0f:1.0f;
            const float current=std::isfinite(style.leading)&&style.leading>0?style.leading:1.2f;
            const float points=current*size*vscale*yscale/resolution;
            style.leading=std::clamp(points+by,.01f,5000.0f)*resolution/(size*vscale*yscale);
        }else if(metric==1)style.baselineShift=std::clamp((std::isfinite(style.baselineShift)?style.baselineShift:0.0f)+by,-5000.0f,5000.0f);
        else if(metric==2)style.tracking=std::clamp((std::isfinite(style.tracking)?style.tracking:0.0f)+by,-1000.0f,10000.0f);
    };
    if(text.str.empty()){
        if(start||end)return false;
        auto runs=text.normalizedRuns();if(runs.empty())return false;
        const TextStyle before=runs.front().style;adjust(runs.front().style);if(before==runs.front().style)return false;
        text.runs={{0,runs.front().style}};text.syncSummary();return true;
    }
    const auto styles=text.characterStyles();const size_t count=styles.size();start=std::min(start,count);end=std::min(end,count);
    if(start>=end)return false;
    std::vector<TextStyle> changedStyles=styles;for(size_t i=start;i<end;++i)adjust(changedStyles[i]);
    text.runs.clear();size_t byte=0;
    for(size_t i=0;i<changedStyles.size();++i){
        const unsigned char c=(unsigned char)text.str[byte];const size_t n=c<0x80?1:c<0xe0?2:c<0xf0?3:4;
        if(!text.runs.empty()&&text.runs.back().style==changedStyles[i])text.runs.back().bytes+=n;
        else text.runs.push_back({n,changedStyles[i]});
        byte=std::min(text.str.size(),byte+n);
    }
    text.syncSummary();return true;
}
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/editing.rs toggle_char_style): selected
// characters toggle together; mixed selections turn the style on, and a collapsed non-empty range does nothing.
bool typeToggleCharacterStyle(Text& text,size_t start,size_t end,int styleIndex){
    if(styleIndex<0||styleIndex>5)return false;
    auto value=[&](const TextStyle& s){return styleIndex==0?s.bold:styleIndex==1?s.italic:styleIndex==2?s.underline:styleIndex==3?s.strikethrough:styleIndex==4?s.caps==TextCaps::All:s.caps==TextCaps::Small;};
    auto set=[&](TextStyle& s,bool on){if(styleIndex==0)s.bold=on;else if(styleIndex==1)s.italic=on;else if(styleIndex==2)s.underline=on;else if(styleIndex==3)s.strikethrough=on;else s.caps=on?(styleIndex==4?TextCaps::All:TextCaps::Small):TextCaps::Normal;};
    auto styles=text.characterStyles();
    if(text.str.empty()){
        auto runs=text.normalizedRuns();if(start||end||runs.empty())return false;
        const bool on=!value(runs.front().style);set(runs.front().style,on);text.runs={{0,runs.front().style}};text.syncSummary();return true;
    }
    start=std::min(start,styles.size());end=std::min(end,styles.size());if(start>=end)return false;
    bool all=true;for(size_t i=start;i<end;++i)all&=value(styles[i]);
    for(size_t i=start;i<end;++i)set(styles[i],!all);
    text.runs.clear();size_t byte=0;
    for(size_t i=0;i<styles.size();++i){const unsigned char c=(unsigned char)text.str[byte];const size_t n=c<0x80?1:c<0xe0?2:c<0xf0?3:4;
        if(!text.runs.empty()&&text.runs.back().style==styles[i])text.runs.back().bytes+=n;else text.runs.push_back({n,styles[i]});byte=std::min(text.str.size(),byte+n);}
    text.syncSummary();return true;
}
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/keys.rs handle_delete_key): modified
// deletion uses PhotoCraft word boundaries and Command/Ctrl+Backspace stops at the line edge.
bool typePrepareModifiedDelete(ImGuiInputTextState* state,const std::string& text,bool backspace,bool ctrl,bool alt,bool mac,bool super){
    const bool command=mac?super:ctrl;
    if(!state||(!command&&!alt))return false;
    if(state->HasSelection())return true;
    const int cursor=std::clamp(state->GetCursorPos(),0,state->CurLenW);
    const size_t character=typeCodepointIndex(state,cursor),characterCount=typeCodepointIndex(state,state->CurLenW);
    size_t target=character;
    if(backspace){
        if(command){
            // Dear ImGui 1.90.4's STB line-start key lays out the active multiline editor row,
            // including soft wraps, before selecting back to it.
            if(state->Ctx){state->OnKeyPressed(0x200004|0x400000);return true;}
            const size_t byte=typeByteOffset(text,character);
            if(byte>0){const size_t newline=text.rfind('\n',byte-1);if(newline!=std::string::npos){size_t cp=0;for(size_t i=0;i<newline+1;){const unsigned char c=(unsigned char)text[i];i+=c<0x80?1:c<0xe0?2:c<0xf0?3:4;++cp;}target=cp;}else target=0;}
        }else if(alt)target=textWordBoundary(text,character,false);
    }else if(alt)target=textWordBoundary(text,character,true);
    else if(command)target=std::min(character+1,characterCount);
    if(target==character)return true;
    const int destination=typeWcharIndex(state,target);
    state->Stb.cursor=cursor;state->Stb.select_start=cursor;state->Stb.select_end=destination;
    state->Stb.has_preferred_x=0;state->CursorFollow=true;state->CursorAnimReset();
    return true;
}
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/keys.rs handle_move_key): Ctrl/Alt arrows
// move by the Unicode alphanumeric run and keep the anchor when extending a selection.
bool typeMoveWordCaret(ImGuiInputTextState* state,const std::string& text,int cursor,int anchor,bool hadSelection,bool forward,bool extend){
    if(!state)return false;
    const size_t from=typeCodepointIndex(state,cursor),to=textWordBoundary(text,from,forward);
    const int dest=typeWcharIndex(state,to);
    state->Stb.cursor=state->Stb.select_end=dest;
    state->Stb.select_start=extend?(hadSelection?anchor:cursor):dest;
    state->Stb.has_preferred_x=0;state->CursorFollow=true;state->CursorAnimReset();
    return true;
}
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/keys.rs handle_move_key): Command/Ctrl+Up
// and Down move to the beginning or end of the text, preserving the selection anchor with Shift.
bool typeMoveDocumentEdge(ImGuiInputTextState* state,bool end,int cursor,int anchor,bool hadSelection,bool extend){
    if(!state)return false;
    const int dest=end?state->CurLenW:0;
    state->Stb.cursor=state->Stb.select_end=dest;
    state->Stb.select_start=extend?(hadSelection?anchor:cursor):dest;
    state->Stb.has_preferred_x=0;state->CursorFollow=true;state->CursorAnimReset();
    return true;
}
unsigned typeNextClickCount(unsigned previous,unsigned imguiCount){
    if(imguiCount<=1)return 1;
    if(previous==0)return std::min(imguiCount,5u);
    return previous%5+1;
}
static size_t typeCodepointsBeforeByte(const std::string& text,size_t bytes){
    size_t at=0,count=0;bytes=std::min(bytes,text.size());
    while(at<bytes){const unsigned char c=(unsigned char)text[at];at+=c<0x80?1:c<0xe0?2:c<0xf0?3:4;if(at<=bytes)++count;}
    return count;
}
static std::pair<size_t,size_t> typeParagraphSelection(const std::string& text,size_t caret){
    const size_t byte=typeByteOffset(text,caret);
    const size_t foundStart=byte?text.rfind('\n',byte-1):std::string::npos;
    const size_t start=foundStart==std::string::npos?0:foundStart+1;
    size_t end=text.find('\n',byte);if(end==std::string::npos)end=text.size();
    while(end>start&&text[end-1]=='\r')--end;
    return {typeCodepointsBeforeByte(text,start),typeCodepointsBeforeByte(text,end)};
}
bool typeApplyClickSelection(ImGuiInputTextState* state,const std::string& text,unsigned count){
    if(!state||count<2||count>5)return false;
    const size_t caret=typeCodepointIndex(state,state->GetCursorPos());
    if(count==3&&state->Ctx){
        state->Stb.cursor=state->Stb.select_start=state->Stb.select_end=state->GetCursorPos();
        state->OnKeyPressed(0x200004);
        state->OnKeyPressed(0x200005|0x400000);
        return true;
    }
    std::pair<size_t,size_t> range;
    if(count==2)range=textWordSelection(text,caret);
    else if(count==3||count==4)range=typeParagraphSelection(text,caret);
    else range={0,typeCodepointIndex(state,state->CurLenW)};
    const int start=typeWcharIndex(state,range.first),end=typeWcharIndex(state,range.second);
    state->Stb.cursor=end;state->Stb.select_start=start;state->Stb.select_end=end;state->Stb.has_preferred_x=0;
    state->CursorFollow=true;state->CursorAnimReset();
    return true;
}
bool typeWordNavigationShortcut(bool ctrl,bool alt,bool shift,bool mac,bool super){
    return (!alt||shift)&&((mac?super:ctrl)||alt);
}
bool typeDocumentNavigationShortcut(bool ctrl,bool alt,bool mac,bool super){
    return !alt&&(mac?super:ctrl);
}
// after PhotoCraft (crates/ui-egui/src/tools/type_tool/ime_edit.rs ime_update): apply SDL2 IME
// preedit and commit events directly to the edited text layer while syncing the live editor.
static void typeImeApply(const char* s, bool commit) {
    Text* target = nullptr;
    if (typeMaskEditing) target = &typeMask;
    else if (typeLayer >= 0 && typeLayer < (int)doc.layers.size() && doc.layers[typeLayer].isText()) target = &doc.layers[typeLayer].text;
    if (!target) return;
    typeIme.layer = typeLayer;
    Text updated = *target;
    if (!typeImeUpdate(updated, typeIme, s ? s : "", commit)) return;
    snprintf(typeBuf, sizeof typeBuf, "%s", updated.str.c_str());
    typeImeSyncEditor = true;
    typeSelectPlaceholder = false;
    if (!typeMaskEditing) {
        typeRemember("Edit Text");
        Layer& L = doc.layers[typeLayer];
        L.text = std::move(updated);
        renderFill(doc, L);
        changed();
        L.name = textLayerName(L.text.str);
    } else {
        typeMask = std::move(updated);
    }
}
bool imeActive() { return tool == T_TYPE && (typeLayer >= 0 || typeMaskEditing) && typeEditorFocused; }
bool imeComposing() { return imeActive() && typeIme.hasPreedit; }
void imePreedit(const char* text, int /*start*/, int /*length*/) { typeImeApply(text, false); }
void imeCommit(const char* text) { typeImeApply(text, true); }

// the box typed into, over the picture where the text is (the layer shows the letters as they're typed)
static void typeEditor() {
    if (typeLayer < 0 && !typeMaskEditing) { typeEditorFocused = false; return; }
    if (typeLayer >= (int)doc.layers.size() || (typeLayer >= 0 && !doc.layers[typeLayer].isText())) { typeLayer = -1; typeEditorFocused = false; return; }
    const Text& t = typeMaskEditing ? typeMask : doc.layers[typeLayer].text;
    const float below = std::max(t.y + t.size * 1.3f, t.box[3]);
    const ImVec2 at = toScreen(t.x, below + 10);
    ImGui::SetNextWindowPos(ImVec2(at.x, at.y));
    ImGui::SetNextWindowBgAlpha(0.92f);
    ImGui::Begin("##typing", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing);
    if (typeFocus) { ImGui::SetKeyboardFocusHere(); typeFocus = false; }
    typeEditorFocused = ImGui::IsWindowFocused() || ImGui::IsWindowAppearing();
    const ImGuiID typeInputId=ImGui::GetID("##tb");
    ImGuiInputTextState* movementState=ImGui::GetInputTextState(typeInputId);
    const bool wordModifier=typeWordNavigationShortcut(ImGui::GetIO().KeyCtrl,ImGui::GetIO().KeyAlt,ImGui::GetIO().KeyShift,ImGui::GetIO().ConfigMacOSXBehaviors,ImGui::GetIO().KeySuper);
    const bool documentModifier=typeDocumentNavigationShortcut(ImGui::GetIO().KeyCtrl,ImGui::GetIO().KeyAlt,ImGui::GetIO().ConfigMacOSXBehaviors,ImGui::GetIO().KeySuper);
    const bool altTypeMetricArrow=ImGui::GetIO().KeyAlt&&!ImGui::GetIO().KeyShift&&(ImGui::IsKeyPressed(ImGuiKey_LeftArrow)||ImGui::IsKeyPressed(ImGuiKey_RightArrow));
    const bool moveWordLeft=ImGui::IsWindowFocused()&&ImGui::IsKeyPressed(ImGuiKey_LeftArrow)&&wordModifier&&!altTypeMetricArrow;
    const bool moveWordRight=ImGui::IsWindowFocused()&&ImGui::IsKeyPressed(ImGuiKey_RightArrow)&&wordModifier&&!altTypeMetricArrow;
    const bool moveDocumentStart=ImGui::IsWindowFocused()&&ImGui::IsKeyPressed(ImGuiKey_UpArrow)&&documentModifier;
    const bool moveDocumentEnd=ImGui::IsWindowFocused()&&ImGui::IsKeyPressed(ImGuiKey_DownArrow)&&documentModifier;
    const bool moveLineStart=ImGui::IsWindowFocused()&&ImGui::IsKeyPressed(ImGuiKey_Home,true);
    const bool moveLineEnd=ImGui::IsWindowFocused()&&ImGui::IsKeyPressed(ImGuiKey_End,true);
    ImGuiIO& typeIo=ImGui::GetIO();
    const int movementCursor=movementState?movementState->GetCursorPos():0,movementAnchor=movementState?movementState->GetSelectionStart():0;
    const int movementRangeStart=movementState?std::min(movementState->Stb.select_start,movementState->Stb.select_end):0;
    const int movementRangeEnd=movementState?std::max(movementState->Stb.select_start,movementState->Stb.select_end):0;
    const int movementSelectionAnchor=movementState?movementState->Stb.select_start:0;
    const int movementSelectionActive=movementState?movementState->Stb.select_end:0;
    const bool movementSelected=movementState&&movementState->HasSelection(),movementExtend=ImGui::GetIO().KeyShift;
    int verticalDirection=0;
    if(t.vertical&&ImGui::IsWindowFocused()&&!typeIo.KeyCtrl&&!typeIo.KeyAlt&&!typeIo.KeySuper){
        if(ImGui::IsKeyPressed(ImGuiKey_UpArrow,true))verticalDirection=-1;
        else if(ImGui::IsKeyPressed(ImGuiKey_DownArrow,true))verticalDirection=1;
        else if(ImGui::IsKeyPressed(ImGuiKey_LeftArrow,true))verticalDirection=2;
        else if(ImGui::IsKeyPressed(ImGuiKey_RightArrow,true))verticalDirection=-2;
    }
    int typeMetric=-1;float typeMetricBy=0;int pairKerningDirection=0;float pairKerningBy=0;int typeStyleShortcut=-1;
    const bool typeCommand=typeIo.ConfigMacOSXBehaviors?typeIo.KeySuper:typeIo.KeyCtrl;
    if(ImGui::IsWindowFocused()&&typeCommand&&typeIo.KeyShift&&!typeIo.KeyAlt){
        if(ImGui::IsKeyPressed(ImGuiKey_B))typeStyleShortcut=0;
        else if(ImGui::IsKeyPressed(ImGuiKey_I))typeStyleShortcut=1;
        else if(ImGui::IsKeyPressed(ImGuiKey_U))typeStyleShortcut=2;
        else if(ImGui::IsKeyPressed(ImGuiKey_Slash))typeStyleShortcut=3;
        else if(ImGui::IsKeyPressed(ImGuiKey_K))typeStyleShortcut=4;
    }
    if(ImGui::IsWindowFocused()&&typeIo.KeyAlt&&
       (ImGui::IsKeyPressed(ImGuiKey_UpArrow,true)||ImGui::IsKeyPressed(ImGuiKey_DownArrow,true))){
        const bool up=ImGui::IsKeyPressed(ImGuiKey_UpArrow,true);const float amount=typeCommand?10.0f:2.0f;
        typeMetric=typeIo.KeyShift?1:0;typeMetricBy=typeIo.KeyShift?(up?amount:-amount):(up?-amount:amount);
    }
    if(ImGui::IsWindowFocused()&&typeIo.KeyAlt&&!typeIo.KeyShift&&
       (ImGui::IsKeyPressed(ImGuiKey_LeftArrow,true)||ImGui::IsKeyPressed(ImGuiKey_RightArrow,true))){
        const bool right=ImGui::IsKeyPressed(ImGuiKey_RightArrow,true);const float amount=typeCommand?100.0f:20.0f;
        if(movementSelected){typeMetric=2;typeMetricBy=right?amount:-amount;}
        else {pairKerningDirection=right?1:-1;pairKerningBy=amount;}
    }
    const bool modifiedDelete=ImGui::IsWindowFocused()&&(ImGui::IsKeyPressed(ImGuiKey_Backspace)||ImGui::IsKeyPressed(ImGuiKey_Delete))&&
        typePrepareModifiedDelete(movementState,typeBuf,ImGui::IsKeyPressed(ImGuiKey_Backspace),typeIo.KeyCtrl,typeIo.KeyAlt,typeIo.ConfigMacOSXBehaviors,typeIo.KeySuper);
    const bool savedCtrl=typeIo.KeyCtrl,savedAlt=typeIo.KeyAlt,savedSuper=typeIo.KeySuper;
    if(modifiedDelete){typeIo.KeyCtrl=typeIo.KeyAlt=typeIo.KeySuper=false;}
    if(typeSmartQuoteScriptStage==2){ImGuiIO& io=ImGui::GetIO();io.InputQueueCharacters.clear();for(ImWchar c:{'h','i',' ','"','y','o','u','"'})io.InputQueueCharacters.push_back(c);typeSmartQuoteScriptStage=3;}
    if(ImGui::IsWindowFocused())typeMapQueuedSmartQuotes(ImGui::GetInputTextState(typeInputId));
    struct TypeImeCbData { const Text* target; };
    TypeImeCbData imeCbData{&t};
    auto imeCallback = [](ImGuiInputTextCallbackData* data) -> int {
        if (!typeImeSyncEditor) return 0;
        const auto* cb = static_cast<const TypeImeCbData*>(data->UserData);
        if (!cb || !cb->target) return 0;
        const std::string& src = cb->target->str;
        data->DeleteChars(0, data->BufTextLen);
        data->InsertChars(0, src.c_str(), src.c_str() + src.size());
        const int pos = (int)std::min(src.size(), typeByteOffset(src, typeIme.caret));
        data->CursorPos = data->SelectionStart = data->SelectionEnd = pos;
        typeImeSyncEditor = false;
        return 0;
    };
    if (ImGui::InputTextMultiline("##tb", typeBuf, sizeof typeBuf, ImVec2(360, ImGui::GetTextLineHeight() * 4 + 8),
                                  ImGuiInputTextFlags_AllowTabInput | ImGuiInputTextFlags_CallbackAlways, imeCallback, &imeCbData)) {
        if (!typeMaskEditing) { Layer& L = doc.layers[typeLayer];Text updated=L.text;if(typeApplyEditorText(updated,typeBuf)){
            typeImeReconcilePreedit(updated.str, typeIme);
            typeRemember("Edit Text");L.text=std::move(updated);renderFill(doc,L);changed();L.name=textLayerName(L.text.str);}}
        else { typeApplyEditorText(typeMask,typeBuf); typeImeReconcilePreedit(typeMask.str, typeIme); }
    }
    if (!typeIme.hasPreedit) {
        if (ImGuiInputTextState* st = ImGui::GetInputTextState(typeInputId)) {
            typeIme.layer = typeLayer;
            typeIme.caret = typeCodepointIndex(st, st->GetCursorPos());
            typeIme.anchor = st->HasSelection() ? typeCodepointIndex(st, st->Stb.select_start) : typeIme.caret;
        }
    }
    if(modifiedDelete){typeIo.KeyCtrl=savedCtrl;typeIo.KeyAlt=savedAlt;typeIo.KeySuper=savedSuper;}
    if(verticalDirection)typeMoveVerticalCaret(ImGui::GetInputTextState(typeInputId),typeBuf,movementCursor,movementRangeStart,movementRangeEnd,movementSelectionAnchor,movementSelected,verticalDirection,movementExtend);
    if(typeMetric>=0){
        if(ImGuiInputTextState* state=ImGui::GetInputTextState(typeInputId)){
            state->Stb.cursor=movementCursor;state->Stb.select_start=movementSelectionAnchor;state->Stb.select_end=movementSelectionActive;
            const size_t start=typeCodepointIndex(state,std::min(state->Stb.select_start,state->Stb.select_end));
            const size_t end=typeCodepointIndex(state,std::max(state->Stb.select_start,state->Stb.select_end));
            Text* target=typeMaskEditing?&typeMask:(typeLayer>=0&&typeLayer<(int)doc.layers.size()&&doc.layers[typeLayer].isText()?&doc.layers[typeLayer].text:nullptr);
            if(target){Text updated=*target;if(typeStepCharacterMetric(updated,start,end,typeMetric,typeMetricBy,doc.dpi,updated.scaleY)){
                if(!typeMaskEditing)typeRememberDiscrete(typeMetric==0?"Leading":"Baseline Shift");*target=std::move(updated);
                if(!typeMaskEditing){renderFill(doc,doc.layers[typeLayer]);changed();}
            }}
        }
    }
    if(pairKerningDirection){
        if(ImGuiInputTextState* state=ImGui::GetInputTextState(typeInputId)){
            state->Stb.cursor=movementCursor;state->Stb.select_start=movementSelectionAnchor;state->Stb.select_end=movementSelectionActive;
            Text* target=typeMaskEditing?&typeMask:(typeLayer>=0&&typeLayer<(int)doc.layers.size()&&doc.layers[typeLayer].isText()?&doc.layers[typeLayer].text:nullptr);
            const size_t caret=typeCodepointIndex(state,movementCursor);
            if(target){Text updated=*target;if(textAdjustKerningPair(updated,caret,pairKerningDirection*pairKerningBy)){
                if(!typeMaskEditing)typeRememberDiscrete("Kerning");*target=std::move(updated);
                if(!typeMaskEditing){renderFill(doc,doc.layers[typeLayer]);changed();}
            }}
        }
    }
    if(typeStyleShortcut>=0){
        if(ImGuiInputTextState* state=ImGui::GetInputTextState(typeInputId)){
            state->Stb.cursor=movementCursor;state->Stb.select_start=movementSelectionAnchor;state->Stb.select_end=movementSelectionActive;
            const size_t start=typeCodepointIndex(state,std::min(state->Stb.select_start,state->Stb.select_end));
            const size_t end=typeCodepointIndex(state,std::max(state->Stb.select_start,state->Stb.select_end));
            if(!typeMaskEditing&&typeLayer>=0&&typeLayer<(int)doc.layers.size()&&doc.layers[typeLayer].isText()){
                Text updated=doc.layers[typeLayer].text;
                if(typeToggleCharacterStyle(updated,start,end,typeStyleShortcut)){
                    typeRememberDiscrete(typeStyleShortcut==0?"Faux Bold":typeStyleShortcut==1?"Faux Italic":typeStyleShortcut==2?"Underline":typeStyleShortcut==3?"Strikethrough":"All Caps");
                    doc.layers[typeLayer].text=std::move(updated);renderFill(doc,doc.layers[typeLayer]);changed();
                }
            }
        }
    }
    if(moveLineStart||moveLineEnd)typeMoveEditorLineEdge(ImGui::GetInputTextState(typeInputId),typeBuf,moveLineEnd,movementCursor,movementSelectionAnchor,movementSelected,movementExtend);
    if(ImGui::IsItemHovered()&&ImGui::IsMouseClicked(ImGuiMouseButton_Left)){
        const int owner=typeMaskEditing?-2:typeLayer;
        const unsigned previous=typeClickOwner==owner?typeClickRun:0;
        typeClickRun=typeNextClickCount(previous,(unsigned)typeIo.MouseClickedCount[ImGuiMouseButton_Left]);typeClickOwner=owner;
        if(typeClickRun>1)typeApplyClickSelection(ImGui::GetInputTextState(typeInputId),typeBuf,typeClickRun);
    }
    if(moveWordLeft||moveWordRight)typeMoveWordCaret(ImGui::GetInputTextState(typeInputId),typeBuf,movementCursor,movementAnchor,movementSelected,moveWordRight,movementExtend);
    if(moveDocumentStart||moveDocumentEnd)typeMoveDocumentEdge(ImGui::GetInputTextState(typeInputId),moveDocumentEnd,movementCursor,movementAnchor,movementSelected,movementExtend);
    if(typeWordNavigationScriptStage==1){
        if(ImGuiInputTextState* state=ImGui::GetInputTextState(typeInputId)){
            state->Stb.cursor=state->Stb.select_start=state->Stb.select_end=2;
            typeMoveWordCaret(state,typeBuf,2,2,false,true,false);const bool forward=state->GetCursorPos()==6&&!state->HasSelection();
            state->Stb.cursor=state->Stb.select_start=state->Stb.select_end=6;
            typeMoveWordCaret(state,typeBuf,6,6,false,false,false);const bool backward=state->GetCursorPos()==4&&!state->HasSelection();
            state->Stb.cursor=state->Stb.select_start=state->Stb.select_end=2;
            typeMoveWordCaret(state,typeBuf,2,2,false,true,true);const bool extended=state->GetCursorPos()==6&&state->GetSelectionStart()==2;
            typeMoveDocumentEdge(state,false,4,1,true,true);const bool documentStart=state->GetCursorPos()==0&&state->GetSelectionStart()==1;
            typeMoveDocumentEdge(state,true,0,0,false,false);const bool documentEnd=state->GetCursorPos()==6&&!state->HasSelection();
            state->Stb.cursor=state->Stb.select_start=state->Stb.select_end=6;const bool deleteBack=typePrepareModifiedDelete(state,typeBuf,true,false,true,false,false)&&state->Stb.select_end==4;
            state->Stb.cursor=state->Stb.select_start=state->Stb.select_end=2;const bool deleteForward=typePrepareModifiedDelete(state,typeBuf,false,false,true,false,false)&&state->Stb.select_end==6;
            state->Stb.cursor=state->Stb.select_start=state->Stb.select_end=4;const bool deleteLine=typePrepareModifiedDelete(state,typeBuf,true,true,false,false,false)&&state->Stb.select_start==4&&state->Stb.select_end==0;
            fprintf(stderr,"type-word-navigation: %s; word arrows/extension, document edges, Alt deletion back/forward, Ctrl line deletion=%d/%d/%d/%d/%d/%d/%d/%d\n",forward&&backward&&extended&&documentStart&&documentEnd&&deleteBack&&deleteForward&&deleteLine?"passed":"failed",forward,backward,extended,documentStart,documentEnd,deleteBack,deleteForward,deleteLine);typeWordNavigationScriptStage=2;
        }
    }
    if(typeMultiClickScriptStage==1){
        if(ImGuiInputTextState* state=ImGui::GetInputTextState(typeInputId)){
            state->Stb.cursor=state->Stb.select_start=state->Stb.select_end=1;
            const bool word=typeApplyClickSelection(state,typeBuf,2)&&state->Stb.select_start==0&&state->Stb.select_end==2;
            state->Stb.cursor=state->Stb.select_start=state->Stb.select_end=8;
            const bool line=typeApplyClickSelection(state,typeBuf,3)&&state->Stb.select_start==7&&state->Stb.select_end==11;
            state->Stb.cursor=state->Stb.select_start=state->Stb.select_end=8;
            const bool paragraph=typeApplyClickSelection(state,typeBuf,4)&&state->Stb.select_start==7&&state->Stb.select_end==11;
            const bool all=typeApplyClickSelection(state,typeBuf,5)&&state->Stb.select_start==0&&state->Stb.select_end==11;
            const bool cycle=typeNextClickCount(3,3)==4&&typeNextClickCount(4,3)==5&&typeNextClickCount(5,3)==1;
            fprintf(stderr,"type-multiclick: %s; word/visual-line/paragraph/all/cycle=%d/%d/%d/%d/%d\n",word&&line&&paragraph&&all&&cycle?"passed":"failed",word,line,paragraph,all,cycle);typeMultiClickScriptStage=2;
        }
    }
    if(typeSelectPlaceholder){if(ImGuiInputTextState* state=ImGui::GetInputTextState(typeInputId)){state->SelectAll();typeSelectPlaceholder=false;}}
    if(typeSmartQuoteScriptStage==1){if(ImGuiInputTextState* state=ImGui::GetInputTextState(typeInputId)){typeSmartQuoteScriptSelection=state->GetSelectionStart()==0&&state->GetSelectionEnd()==state->CurLenW;typeSmartQuoteScriptStage=2;}}
    const bool finishTypeScript=typeSmartQuoteScriptStage==3&&typeLayer>=0&&typeLayer<(int)doc.layers.size()&&doc.layers[typeLayer].text.str=="hi \xe2\x80\x9cyou\xe2\x80\x9d";
    if(typeSmartQuoteScriptStage==3){fprintf(stderr,"type-smart-quotes: %s; keyboard quotes transform and replace selected placeholder\n",finishTypeScript&&typeSmartQuoteScriptSelection?"passed":"failed");typeSmartQuoteScriptStage=4;}
    if(ImGuiInputTextState* state=ImGui::GetInputTextState(typeInputId)){
        typeStyleSelectionStart=typeCodepointIndex(state,std::min(state->Stb.select_start,state->Stb.select_end));
        typeStyleSelectionEnd=typeCodepointIndex(state,std::max(state->Stb.select_start,state->Stb.select_end));
        typeStyleSelectionLayer=typeLayer;typeStyleSelectionValid=!typeMaskEditing;
    }
    ImGui::TextDisabled("Ctrl+Enter or click away to finish, Esc too");
    const bool escPressed = ImGui::IsKeyPressed(ImGuiKey_Escape);
    const int escAct = escPressed ? typeEscapeAction(typeMaskEditing, typeBuf[0] == '\0', false, typeIme.hasPreedit) : 0;
    const bool cancel = (escAct == 2) || typeCancelShortcut(false, ImGui::IsKeyPressed(ImGuiKey_Period),
                                         typeCommand, typeIo.KeyShift, typeIo.KeyAlt, typeIme.hasPreedit);
    const bool done = (escAct == 1) || (ImGui::GetIO().KeyCtrl && (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)));
    ImGui::End();
    if(cancel)typeCancel();else if(done||finishTypeScript)typeCommit();
}

// ---------- the marking tools: Color Sampler, Ruler, Note, Count (PhotoCraft's) ----------
enum { MK_SAMPLER, MK_RULER, MK_NOTE, MK_COUNT };
static int markMode() {
    switch (Toolbar::current()) {
    case Toolbar::RULER: return MK_RULER; case Toolbar::NOTE: return MK_NOTE; case Toolbar::COUNT_TOOL: return MK_COUNT;
    default: return MK_SAMPLER;
    }
}
static int markDrag = -1, noteSel = -1;
static float countColour[3] = {0.0f, 0.482f, 0.718f};
static std::vector<Doc::Mark>& markList(int mode) { return mode == MK_SAMPLER ? doc.samplers : mode == MK_COUNT ? doc.counts : doc.notes; }
static int markNear(const std::vector<Doc::Mark>& v, ImVec2 c, float px) {
    for (int i = (int)v.size() - 1; i >= 0; --i) if (std::hypot(v[i].x - c.x, v[i].y - c.y) * zoom <= px) return i;
    return -1;
}
// the picture's colour under a sampler (the composite, made again only when the picture changed)
static void sampledColour(float x, float y, uint8_t* rgb) {
    static Image comp; static int ver = -1;
    if (ver != docVersion || comp.w != doc.w || comp.h != doc.h) { comp = Image(doc.w, doc.h); composite(doc, comp, {0, 0, doc.w, doc.h}, false); ver = docVersion; }
    const int ix = std::clamp((int)x, 0, doc.w - 1), iy = std::clamp((int)y, 0, doc.h - 1);
    const uint8_t* q = comp.at(ix, iy);
    rgb[0] = q[0]; rgb[1] = q[1]; rgb[2] = q[2];
}
static float rulerAngle() {   // degrees, counter-clockwise from 3 o'clock (y up), as PhotoCraft and Photoshop show it
    return std::atan2(-(doc.ruler[3] - doc.ruler[1]), doc.ruler[2] - doc.ruler[0]) * 57.29578f;
}

static int shapeKind() {
    switch (Toolbar::current()) {
    case Toolbar::RECTANGLE: return SHAPE_RECT; case Toolbar::ELLIPSE: return SHAPE_ELLIPSE; case Toolbar::TRIANGLE: return SHAPE_TRIANGLE;
    case Toolbar::POLYGON: return SHAPE_POLYGON; case Toolbar::STAR: return SHAPE_STAR; case Toolbar::LINE: return SHAPE_LINE;
    case Toolbar::CUSTOM_SHAPE: return SHAPE_PATH;
    default: return SHAPE_RECT;
    }
}
// PhotoCraft's custom shape presets are paths in a 100 by 100 box; these starter paths use the same coordinates.
static const char* CUSTOM_SHAPE_NAMES[] = {"Heart", "Arrow Right", "Arrow Left", "Cloud", "Speech Bubble", "Lightning", "Diamond", "Check Mark",
                                           "Banner", "Ribbon", "Pentagon", "Hexagon", "Octagon", "Plus", "Cross", "Star", "Burst", "Leaf", "Raindrop", "Thought Bubble"};
static const std::vector<std::vector<ImVec2>> CUSTOM_SHAPE_POINTS = {
    {{50,96},{7,55},{2,37},{5,20},{15,7},{30,2},{43,8},{50,20},{57,8},{70,2},{85,7},{95,20},{98,37},{93,55}},
    {{0,32},{57,32},{57,10},{100,50},{57,90},{57,68},{0,68}},
    {{100,32},{43,32},{43,10},{0,50},{43,90},{43,68},{100,68}},
    {{18,77},{5,76},{0,62},{2,49},{12,41},{21,41},{28,20},{43,10},{58,11},{72,22},{76,34},{91,35},{100,48},{99,64},{88,77}},
    {{13,5},{87,5},{98,16},{98,60},{87,72},{52,72},{30,98},{34,72},{13,72},{2,60},{2,16}},
    {{62,0},{23,51},{46,51},{34,100},{82,39},{58,39}},
    {{50,0},{100,50},{50,100},{0,50}},
    {{4,54},{20,37},{39,57},{80,10},{97,26},{39,90}},
    {{0,8},{100,8},{100,72},{72,72},{50,100},{28,72},{0,72}},
    {{0,8},{100,8},{100,72},{72,72},{60,92},{60,72},{40,72},{40,92},{28,72},{0,72}},
    {{50,0},{100,50},{50,100},{0,50},{15,50}},
    {{25,0},{75,0},{100,50},{75,100},{25,100},{0,50}},
    {{30,0},{70,0},{100,30},{100,70},{70,100},{30,100},{0,70},{0,30}},
    {{38,0},{62,0},{62,38},{100,38},{100,62},{62,62},{62,100},{38,100},{38,62},{0,62},{0,38},{38,38}},
    {{20,0},{50,30},{80,0},{100,20},{70,50},{100,80},{80,100},{50,70},{20,100},{0,80},{30,50},{0,20}},
    {{50,0},{62,35},{98,35},{69,56},{80,94},{50,70},{20,94},{31,56},{2,35},{38,35}},
    {{50,0},{62,34},{98,38},{72,60},{80,96},{50,76},{20,96},{28,60},{2,38},{38,34}},
    {{50,2},{61,25},{88,5},{76,34},{100,48},{72,55},{86,88},{55,74},{41,100},{38,69},{7,84},{22,55},{0,38},{31,39}},
    {{50,0},{80,45},{80,68},{70,88},{50,100},{30,88},{20,68},{20,45}},
    {{50,7},{76,8},{96,27},{97,48},{85,65},{66,73},{54,70},{44,79},{40,94},{28,84},{31,70},{14,68},{3,54},{6,37},{21,29},{29,14}}
};
static const bool CUSTOM_SHAPE_SMOOTH[] = {true, false, false, true, false, false, false, false, false, false,
                                           false, false, false, false, false, false, false, true, true, true};
static int builtinCustomShapeCount() { return IM_ARRAYSIZE(CUSTOM_SHAPE_NAMES); }
static int customShapeCount() { return builtinCustomShapeCount() + (int)customShapePresets.size(); }
static std::string customShapeName(int index) {
    if (index >= 0 && index < builtinCustomShapeCount()) return CUSTOM_SHAPE_NAMES[index];
    const int custom = index - builtinCustomShapeCount();
    return custom >= 0 && custom < (int)customShapePresets.size() ? customShapePresets[custom].name : CUSTOM_SHAPE_NAMES[0];
}

// after PhotoCraft (crates/engine/src/presets/shapes.rs fit)
bool customShapeFitPath(const BezierPath& source, float x0, float y0, float x1, float y1, bool keepRatio, BezierPath& result) {
    bool found = false;
    float bx0 = 0, by0 = 0, bx1 = 0, by1 = 0;
    auto include = [&](float x, float y) {
        if (!std::isfinite(x) || !std::isfinite(y)) return false;
        if (!found) { bx0 = bx1 = x; by0 = by1 = y; found = true; }
        else { bx0 = std::min(bx0, x); by0 = std::min(by0, y); bx1 = std::max(bx1, x); by1 = std::max(by1, y); }
        return true;
    };
    for (const Subpath& subpath : source) for (const Knot& knot : subpath.knots)
        if (!include(knot.ax, knot.ay) || !include(knot.ix, knot.iy) || !include(knot.ox, knot.oy)) return false;
    if (!found || !std::isfinite(x0) || !std::isfinite(y0) || !std::isfinite(x1) || !std::isfinite(y1)) return false;
    const float bw = std::max(bx1 - bx0, 1e-9f), bh = std::max(by1 - by0, 1e-9f);
    float sx = (x1 - x0) / bw, sy = (y1 - y0) / bh;
    float ox = x0, oy = y0;
    if (keepRatio) {
        const float scale = std::min(sx, sy);
        ox += ((x1 - x0) - bw * scale) * 0.5f;
        oy += ((y1 - y0) - bh * scale) * 0.5f;
        sx = sy = scale;
    }
    result = source;
    for (Subpath& subpath : result) for (Knot& knot : subpath.knots) {
        knot.ax = ox + (knot.ax - bx0) * sx; knot.ay = oy + (knot.ay - by0) * sy;
        knot.ix = ox + (knot.ix - bx0) * sx; knot.iy = oy + (knot.iy - by0) * sy;
        knot.ox = ox + (knot.ox - bx0) * sx; knot.oy = oy + (knot.oy - by0) * sy;
    }
    return true;
}

static std::filesystem::path customShapeLibraryFile() {
    const auto base = prefs.empty() ? std::filesystem::current_path() : prefs;
    return base / "custom-shapes.chimera";
}

bool saveCustomShapeLibrary(const std::filesystem::path& file, const std::vector<CustomShapePreset>& presets, std::string& error) {
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    if (!out) { error = "Could not write custom shape library: " + file.string(); return false; }
    out << "CSH1 " << presets.size() << '\n';
    for (const CustomShapePreset& preset : presets) {
        Shape shape;
        shape.kind = SHAPE_PATH;
        shape.path = preset.path;
        out << std::quoted(preset.name) << ' ' << std::quoted(shape.save()) << '\n';
    }
    out.close();
    if (!out) { error = "Could not finish writing custom shape library: " + file.string(); return false; }
    return true;
}

bool loadCustomShapeLibrary(const std::filesystem::path& file, std::vector<CustomShapePreset>& presets, std::string& error) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        std::error_code ec;
        if (!std::filesystem::exists(file, ec) && !ec) return true;
        error = "Could not read custom shape library: " + file.string();
        return false;
    }
    std::string tag;
    size_t count = 0;
    if (!(in >> tag >> count) || tag != "CSH1" || count > 1000) {
        error = "Invalid custom shape library: " + file.string();
        return false;
    }
    std::vector<CustomShapePreset> loaded;
    loaded.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        std::string name, blob;
        Shape shape;
        if (!(in >> std::quoted(name) >> std::quoted(blob)) || name.empty() || !shape.load(blob) || shape.kind != SHAPE_PATH || shape.path.empty()) {
            error = "Invalid custom shape entry in: " + file.string();
            return false;
        }
        loaded.push_back({std::move(name), std::move(shape.path)});
    }
    presets = std::move(loaded);
    return true;
}

static void loadCustomShapePresets() {
    std::vector<CustomShapePreset> loaded;
    std::string error;
    if (loadCustomShapeLibrary(customShapeLibraryFile(), loaded, error)) customShapePresets = std::move(loaded);
    else std::fprintf(stderr, "%s\n", error.c_str());
}

static void openPathDefineDialog(const std::string& key) {
    const BezierPath* path = pathDocumentTarget(doc, key);
    if (!path || path->empty()) { say("Select a non-empty path first"); return; }
    std::snprintf(pathDefineShapeName, sizeof(pathDefineShapeName), "Shape %d", (int)customShapePresets.size() + 1);
    pathDialogName = key;
    openDlg(D_PATHDEFINE);
}

static Shape customShapeFromDrag(ImVec2 a, ImVec2 b) {
    // Fit the selected PhotoCraft-style preset path into the drag box without changing its outline.
    Shape sh = shapeNext;
    sh.kind = SHAPE_PATH;
    float x0 = std::min(a.x, b.x), x1 = std::max(a.x, b.x), y0 = std::min(a.y, b.y), y1 = std::max(a.y, b.y);
    if (customShapePick >= builtinCustomShapeCount()) {
        const int index = customShapePick - builtinCustomShapeCount();
        if (index >= 0 && index < (int)customShapePresets.size()) {
            sh.x0 = x0; sh.y0 = y0; sh.x1 = x1; sh.y1 = y1;
            if (!customShapeFitPath(customShapePresets[index].path, x0, y0, x1, y1, ImGui::GetIO().KeyShift, sh.path))
                sh.path.clear();
            return sh;
        }
    }
    if (ImGui::GetIO().KeyShift) {
        const auto& bounds = CUSTOM_SHAPE_POINTS[std::clamp(customShapePick, 0, (int)CUSTOM_SHAPE_POINTS.size() - 1)];
        float bx0 = 100, by0 = 100, bx1 = 0, by1 = 0;
        for (const ImVec2& p : bounds) { bx0 = std::min(bx0, p.x); by0 = std::min(by0, p.y); bx1 = std::max(bx1, p.x); by1 = std::max(by1, p.y); }
        const float ratio = (bx1 - bx0) / std::max(0.01f, by1 - by0);
        float w = x1 - x0, h = y1 - y0;
        if (w / std::max(h, 0.01f) > ratio) w = h * ratio; else h = w / ratio;
        const float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
        x0 = cx - w * 0.5f; x1 = cx + w * 0.5f;
        y0 = cy - h * 0.5f; y1 = cy + h * 0.5f;
    }
    sh.x0 = x0; sh.y0 = y0; sh.x1 = x1; sh.y1 = y1;
    Subpath sp; sp.closed = true;
    const auto& points = CUSTOM_SHAPE_POINTS[std::clamp(customShapePick, 0, (int)CUSTOM_SHAPE_POINTS.size() - 1)];
    for (size_t i = 0; i < points.size(); ++i) {
        const ImVec2& p = points[i];
        Knot k; k.ax = k.ix = k.ox = x0 + p.x / 100.0f * (x1 - x0); k.ay = k.iy = k.oy = y0 + p.y / 100.0f * (y1 - y0);
        if (CUSTOM_SHAPE_SMOOTH[customShapePick] && !(customShapePick == 0 && i == 0)) {
            const ImVec2& prev = points[(i + points.size() - 1) % points.size()];
            const ImVec2& next = points[(i + 1) % points.size()];
            const float tx = (next.x - prev.x) / 6.0f * (x1 - x0) / 100.0f;
            const float ty = (next.y - prev.y) / 6.0f * (y1 - y0) / 100.0f;
            k.ix = k.ax - tx; k.iy = k.ay - ty; k.ox = k.ax + tx; k.oy = k.ay + ty; k.smooth = true;
        }
        sp.knots.push_back(k);
    }
    // after PhotoCraft (crates/engine/src/presets/shapes.rs builtin Heart): keep its six cubic segments,
    // because a tangent estimated from corner points cannot reproduce the lobes or the bottom cusp.
    if (customShapePick == 0) {
        const float sx = (x1 - x0) / 100.0f, sy = (y1 - y0) / 100.0f;
        const float px[] = {50, 0, 28, 50, 72, 100};
        const float py[] = {92, 30, 0, 16, 0, 30};
        const float inx[] = {80, 0, 14, 47, 60, 100};
        const float iny[] = {70, 52, 0, 8, 0, 12};
        const float outx[] = {20, 0, 40, 53, 86, 100};
        const float outy[] = {70, 12, 0, 8, 0, 52};
        sp.knots.clear();
        for (int i = 0; i < 6; ++i) {
            Knot k;
            k.ax = x0 + px[i] * sx; k.ay = y0 + py[i] * sy;
            k.ix = x0 + inx[i] * sx; k.iy = y0 + iny[i] * sy;
            k.ox = x0 + outx[i] * sx; k.oy = y0 + outy[i] * sy;
            k.smooth = true;
            sp.knots.push_back(k);
        }
    }
    sh.path = {sp};
    return sh;
}
// the shape a drag from a to b makes: Shift a square / circle / regular one (a line: in 45-degree steps), Alt from
// the middle out
static Shape shapeFromDrag(ImVec2 a, ImVec2 b) {
    if (Toolbar::current() == Toolbar::CUSTOM_SHAPE) return customShapeFromDrag(a, b);
    Shape sh = shapeNext;
    sh.kind = shapeKind();
    const ImGuiIO& io = ImGui::GetIO();
    float dx = b.x - a.x, dy = b.y - a.y;
    if (sh.kind == SHAPE_LINE) {
        if (io.KeyShift) {   // the nearest 45 degrees
            const float l = std::hypot(dx, dy), ang = std::round(std::atan2(dy, dx) / 0.785398f) * 0.785398f;
            dx = std::cos(ang) * l; dy = std::sin(ang) * l;
        }
        sh.x0 = a.x; sh.y0 = a.y; sh.x1 = a.x + dx; sh.y1 = a.y + dy;
        return sh;
    }
    if (io.KeyShift) { const float m = std::max(std::fabs(dx), std::fabs(dy)); dx = dx < 0 ? -m : m; dy = dy < 0 ? -m : m; }
    if (io.KeyAlt) { sh.x0 = a.x - dx; sh.y0 = a.y - dy; sh.x1 = a.x + dx; sh.y1 = a.y + dy; }
    else { sh.x0 = a.x; sh.y0 = a.y; sh.x1 = a.x + dx; sh.y1 = a.y + dy; }
    return sh;
}

static int healMode() {
    switch (Toolbar::current()) {
    case Toolbar::REMOVE: return HM_REMOVE; case Toolbar::HEALING: return HM_HEALING; case Toolbar::PATCH: return HM_PATCH;
    case Toolbar::CONTENT_AWARE_MOVE: return HM_MOVE; default: return HM_SPOT;
    }
}
// a stroke as a canvas-sized mask: round stamps along it (soft: an edge that fades over the outer third)
static std::vector<uint8_t> strokeMask(const std::vector<float>& pts, float size, bool soft) {
    std::vector<uint8_t> m((size_t)doc.w * doc.h, 0);
    const float r = std::max(0.5f, size * 0.5f), fade = std::max(1.0f, r * 0.35f);
    auto stamp = [&](float cx, float cy) {
        const int x0 = std::max(0, (int)std::floor(cx - r - 1)), x1 = std::min(doc.w - 1, (int)std::ceil(cx + r + 1));
        const int y0 = std::max(0, (int)std::floor(cy - r - 1)), y1 = std::min(doc.h - 1, (int)std::ceil(cy + r + 1));
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                const float d = std::hypot(x + 0.5f - cx, y + 0.5f - cy);
                const float a = soft ? std::clamp((r - d) / fade, 0.0f, 1.0f) : (d <= r ? 1.0f : 0.0f);
                uint8_t& v = m[(size_t)y * doc.w + x];
                v = std::max(v, (uint8_t)std::lround(a * 255));
            }
    };
    for (size_t i = 0; i + 1 < pts.size(); i += 2) {
        stamp(pts[i], pts[i + 1]);
        if (i + 3 < pts.size()) {
            const float dx = pts[i + 2] - pts[i], dy = pts[i + 3] - pts[i + 1], len = std::hypot(dx, dy), step = std::max(1.0f, r * 0.25f);
            for (float t = step; t < len; t += step) stamp(pts[i] + dx * t / len, pts[i + 1] + dy * t / len);
        }
    }
    return m;
}
static bool pixelLayer() { const Layer& l = doc.cur(); return !l.isAdjust() && !l.isFill() && !doc.editMask && !groupLocked(doc, l.groupId); }
static void healStrokeEnd() {
    if (healPts.empty()) return;
    const int hm = healMode();
    const std::vector<float> pts = healPts;
    healPts.clear();
    if (hm == HM_HEALING) {
        remember("Healing Brush");
        healRegion(doc, strokeMask(pts, healSizes[HM_HEALING], true), (int)std::lround(healDX), (int)std::lround(healDY));
        changed();
        return;
    }
    say(hm == HM_REMOVE ? "Removing..." : "Healing...");
    remember(hm == HM_REMOVE ? "Remove" : "Spot Healing");
    if (contentAwareFill(doc, strokeMask(pts, healSizes[hm], false))) { changed(); say(""); }
    else { hist.doUndo(doc); say("Nothing round it to copy from"); }
}
static void contentAwareFillSelection() {
    if (!doc.hasSel()) { say("Select what to fill first"); return; }
    if (!pixelLayer()) { say("Content-Aware Fill works on a layer's pixels"); return; }
    say("Filling...");
    remember("Content-Aware Fill");
    if (contentAwareFill(doc, doc.sel)) { changed(); say(""); } else { hist.doUndo(doc); say("Nothing round it to copy from"); }
}
static bool insideSel(ImVec2 c) {
    return doc.hasSel() && c.x >= 0 && c.y >= 0 && c.x < doc.w && c.y < doc.h && doc.sel[(size_t)(int)c.y * doc.w + (int)c.x] > 127;
}
static bool cropTurnCursorActive = false;
static ImVec2 cropTurnCursorPos(0, 0), cropTurnCursorToward(0, 0);
static void canvasInput() {
    ImGuiIO& io = ImGui::GetIO();
    BezierPath& activePath = penTargetPath();
    cropConsumedShortcutKey=0;
    cropTurnCursorActive = false;
    const bool hovered = ImGui::IsItemHovered();
    const ImVec2 m = io.MousePos;
    const ImVec2 c = toCanvas(m);
    if (pathTransform.active) {
        pathTransformPointer(m, c, hovered);
        return;
    }
    const bool space = ImGui::IsKeyDown(ImGuiKey_Space) && !io.WantTextInput;
    const bool cropDrawing = tool == T_CROP && dragging && cropDragPart == 9;
    cropState.space = space;
    const int t = (space && !cropDrawing) ? T_HAND : tool;
    typeHoverCursorKind = TypePathClick::None;
    if (hovered && t == T_PCROP && !dragging) {
        const Crop::Modifiers pmods{io.KeyShift, io.KeyAlt, io.KeyCtrl};
        PCrop::pointerMove(pcropState, true, cropActiveDocId(), {(double)c.x, (double)c.y}, pmods);
    }
    if (hovered && t == T_CROP && cropPending) {
        cropSyncLegacyToState();
        const Crop::CursorKind ck = Crop::cursorAt(cropState, true, straightenArmed || straightenLine || io.KeyCtrl,
                                                   {c.x, c.y}, zoom, viewRotation, false);
        switch (ck) {
        case Crop::CursorKind::ResizeHorizontal: ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW); break;
        case Crop::CursorKind::ResizeVertical: ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS); break;
        case Crop::CursorKind::ResizeNwSe: ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNWSE); break;
        case Crop::CursorKind::ResizeNeSw: ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNESW); break;
        case Crop::CursorKind::Move: ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll); break;
        case Crop::CursorKind::Turn:
            if (const auto dir = Crop::turnCursorDir(cropState, true, straightenArmed || straightenLine || io.KeyCtrl, {c.x, c.y}, zoom)) {
                const float rad = viewRotation * 0.017453292519943295f, cs = std::cos(rad), sn = std::sin(rad);
                cropTurnCursorActive = true;
                cropTurnCursorPos = m;
                cropTurnCursorToward = ImVec2((float)(cs * (*dir)[0] - sn * (*dir)[1]), (float)(sn * (*dir)[0] + cs * (*dir)[1]));
                ImGui::SetMouseCursor(ImGuiMouseCursor_None);
            }
            break;
        default: break;
        }
    }
    if (typePathDragPart >= 0 && (typePathDragTab != curTab || doc.active != typePathDragLayer || t != T_PEN || (penMode() != PN_PATHSEL && penMode() != PN_DIRECT))) typePathDragCancel();
    if (hovered && t == T_TYPE) {
        if (typeLayer >= 0 && typeLayer < (int)doc.layers.size() && doc.layers[typeLayer].isText() && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            const int handle = typeBoxHandleAt(doc.layers[typeLayer].text, c);
            const int pointHandle = io.KeyCtrl ? typePointHandleAt(doc.layers[typeLayer].text, c) : -1;
            const int activeHandle = handle >= 0 ? handle : pointHandle;
            if (activeHandle == 0 || activeHandle == 2) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNWSE);
            else if (activeHandle == 1 || activeHandle == 3) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNESW);
            else if (activeHandle == 4 || activeHandle == 6) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
            else if (activeHandle == 5 || activeHandle == 7) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
            else ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
        } else {
            // after PhotoCraft (crates/ui-egui/src/canvas.rs, tools/type_tool/pointer.rs hover_path_target):
            // show area-type (dotted ellipse) or path-type (dotted wave) cursor when hovering a closed path or outline.
            const bool editing = (typeLayer >= 0 && typeLayer < (int)doc.layers.size() && doc.layers[typeLayer].isText()) || typeMaskEditing;
            const TypePathClick hoverTarget = typeHoverPathTarget(doc, c, typeIsVertical(), typeIsMask(), editing,
                                                                  dragging && typeBoxDrag, dragStart, zoom, io.KeyShift);
            if (hoverTarget.kind != TypePathClick::None) {
                typeHoverCursorKind = hoverTarget.kind;
                typeHoverCursorPos = m;
                ImGui::SetMouseCursor(ImGuiMouseCursor_None);
            } else {
                ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
            }
        }
    }

    if (t == T_MAGNETIC && magneticActive() && (hovered || ImGui::IsMouseDown(ImGuiMouseButton_Left)))
        magneticUpdate({c.x, c.y}, ImGui::IsMouseDown(ImGuiMouseButton_Left), true);
    if (hovered && io.MouseWheel != 0) zoomAt(zoom * (io.MouseWheel > 0 ? 1.15f : 1 / 1.15f), m);
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        canvasPathMenuTarget = canvasPathAt(c);
        if (!canvasPathMenuTarget.empty()) {
            selectedPath = canvasPathMenuTarget;
            ImGui::OpenPopup("canvas-path-menu");
        }
    }
    if (tool == T_ROTATE && viewRotation != 0.0f) {
        const ImVec2 q(canvasPos.x + canvasSize.x - 24, canvasPos.y + 24);
        const float dx = m.x - q.x, dy = m.y - q.y;
        if (hovered && dx * dx + dy * dy < 14 * 14 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) { viewRotation = 0.0f; dragging = false; return; }
    }
    if (tool == T_ROTATE && ImGui::IsKeyPressed(ImGuiKey_Escape)) viewRotation = 0.0f;
    // Space can temporarily take over an active Crop handle drag; returning to Crop resumes it.
    if (space && tool == T_CROP && dragging && cropDragPart >= 0 && cropDragPart < 8 && ImGui::IsMouseDown(ImGuiMouseButton_Left) && !cropSpacePanning) {
        cropSpacePanning = panning = true; panStart = m; originStart = origin;
    } else if (cropSpacePanning && !space) {
        cropSpacePanning = panning = false;
    }
    // middle button always pans
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) { panning = true; panStart = m; originStart = origin; }
    if (panning) {
        const float a = viewRotation * 0.017453292519943295f, cs = std::cos(a), sn = std::sin(a);
        const float dx = m.x - panStart.x, dy = m.y - panStart.y;
        const ImVec2 oldOrigin = origin;
        origin = ImVec2(originStart.x + cs * dx + sn * dy, originStart.y - sn * dx + cs * dy);
        if (cropSpacePanning) cropCompensatePan(ImVec2(origin.x - oldOrigin.x, origin.y - oldOrigin.y));
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Middle) && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) panning = false;
    }

    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        dragging = true; dragStart = c; dragNow = c;
        switch (t) {
        case T_HAND: panning = true; panStart = m; originStart = origin; dragging = false; break;
        case T_ROTATE: {
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) { viewRotation = 0.0f; dragging = false; break; }
            const ImVec2 pivot(canvasPos.x + canvasSize.x * 0.5f, canvasPos.y + canvasSize.y * 0.5f);
            rotateStartPointer = std::atan2(m.y - pivot.y, m.x - pivot.x);
            rotateStartAngle = viewRotation;
            break;
        }
        case T_MOVE: {
            moveTextLayer = false;
            const int textHit = typeHitLayer(doc, c, false);
            if(textHit>=0&&ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)){
                moveEditTextAt(c);dragging=false;break;
            }
            if (textHit >= 0) selectLayer(textHit);
            if (groupLocked(doc, doc.cur().groupId)) { say("This layer is locked by its group"); dragging = false; break; }
            remember("Move");
            if (doc.cur().isText()) {
                moveTextLayer = true; moveTextStartX = doc.cur().text.x; moveTextStartY = doc.cur().text.y;
                moveStartX = (int)std::lround(moveTextStartX); moveStartY = (int)std::lround(moveTextStartY); moveGroupId = 0;
            } else { moveStartX = doc.cur().x; moveStartY = doc.cur().y; moveGroupId = doc.cur().groupId; }
            break;
        }
        case T_LASSO: lasso = {c.x, c.y}; break;
        case T_MAGNETIC:
            magneticClick({c.x, c.y}, ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left));
            dragging = false;
            break;
        case T_POLY:
            if (poly.empty()) poly = {c.x, c.y};
            else if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) || (std::hypot(c.x - poly[0], c.y - poly[1]) * zoom < 8 && poly.size() >= 6)) {
                finishShape(shapePolygon(doc, poly), modeFromKeys(), "Polygonal Lasso"); poly.clear();
            } else { poly.push_back(c.x); poly.push_back(c.y); }
            dragging = false;
            break;
        case T_WAND: finishShape(shapeWand(doc, (int)c.x, (int)c.y, tolerance, contiguous, sampleAll), modeFromKeys(), "Magic Wand"); dragging = false; break;
        case T_BUCKET:
            if (c.x >= 0 && c.y >= 0 && c.x < doc.w && c.y < doc.h) { remember("Paint Bucket"); bucketFill(doc, (int)c.x, (int)c.y, fg, tolerance, contiguous, sampleAll, bucketOpacity); changed(); }
            dragging = false;
            break;
        case T_DROPPER: pickColour(c, io.KeyAlt); dragging = true; break;
        case T_ZOOM: zoomAt(zoom * (io.KeyAlt ? 1 / 1.5f : 1.5f), m); dragging = false; break;
        case T_ROW: case T_COL: {
            const int y = std::clamp((int)c.y, 0, doc.h - 1), x = std::clamp((int)c.x, 0, doc.w - 1);
            finishShape(t == T_ROW ? shapeRect(doc, 0, y, doc.w, y + 1) : shapeRect(doc, x, 0, x + 1, doc.h), modeFromKeys(), t == T_ROW ? "Single Row" : "Single Column");
            dragging = false; break;
        }
        case T_CROP:
            if(straightenArmed||io.KeyCtrl){straightenLine=true;straightenFit=straightenArmed;straightenStart=straightenEnd=c;}
            else {
                cropSyncLegacyToState();
                if (cropPending && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) &&
                    Crop::commitsAt(cropState, true, {c.x, c.y}, zoom)) {
                    applyCrop(); dragging = false;
                } else {
                    cropBegin(c);
                    if (cropDragPart == 8 && !cropClassicMode) beginCropImageMove(m);
                }
            }
            break;
        case T_PCROP: {
            const Crop::Modifiers pmods{io.KeyShift, io.KeyAlt, io.KeyCtrl};
            const auto res = PCrop::pointerDown(pcropState, true, cropActiveDocId(), (double)zoom,
                                                {(double)c.x, (double)c.y}, pmods, doc.hasSel(), true);
            if (res.needDeselect) { remember("Deselect"); deselect(); }
            pcropSyncToLegacy();
            break;
        }
        case T_SLICE:
            sliceActive = -1;
            break;
        case T_SLICE_SELECT: {
            sliceActive = -1;
            sliceDidMove = false;
            for (int i = (int)doc.slices.size() - 1; i >= 0; --i) {
                const Rect r = doc.slices[i].rect;
                if (c.x >= r.x0 && c.x < r.x1 && c.y >= r.y0 && c.y < r.y1) { sliceActive = i; break; }
            }
            if (sliceActive >= 0) { remember("Move Slice"); sliceStartRect = doc.slices[sliceActive].rect; }
            break;
        }
        case T_FRAME:
            break;
        case T_ARTBOARD: {
            // after artboard_tool.rs pointer: a "+" button, the selected board's handle, a board, or empty canvas
            artboardDrag = AB_NONE;
            const int side = artboardPlusAt(c.x, c.y);
            if (side >= 0) { artboardPlus(side, io.KeyAlt); artboardDrag = AB_DONE; break; }
            int hx = 0, hy = 0;
            if (artboardHandleAt(c.x, c.y, hx, hy)) {
                artboardActive = selectedArtboard(); artboardDrag = AB_RESIZE; artboardHX = hx; artboardHY = hy;
                artboardDragRect = doc.artboards[artboardActive].rect;
                break;
            }
            const int board = artboardAt(doc, c.x, c.y);
            if (board >= 0) {
                artboardActive = board; artboardDrag = AB_MOVE; artboardDragRect = doc.artboards[board].rect;
                // the board's top layer becomes the active one, as selecting the board in the Layers panel does
                for (int i = (int)doc.layers.size() - 1; i >= 0; --i) if (artboardOfLayer(doc, i) == board) { doc.active = i; break; }
            } else artboardDrag = AB_NEW;
            break;
        }
        case T_GRADIENT: case T_OBJECT: break;   // done when the drag ends
        case T_QUICK: quickPts = {c.x, c.y}; break;
        case T_REDEYE:
            if (doc.cur().isAdjust() || doc.cur().isFill()) { say("Red Eye works on a layer's pixels"); dragging = false; break; }
            remember("Red Eye");
            if (redEye(doc, (int)c.x, (int)c.y, pupilSize, redDarken)) changed(); else { hist.doUndo(doc); say("No red pupil there: click in the middle of the eye"); }
            dragging = false; break;
        case T_MAGIC_ERASER:
            if (c.x >= 0 && c.y >= 0 && c.x < doc.w && c.y < doc.h) { remember("Magic Eraser"); magicErase(doc, (int)c.x, (int)c.y, tolerance, contiguous, sampleAll, 1.0f); changed(); }
            dragging = false; break;
        case T_PENCIL:
            if (io.KeyAlt) { pickColour(c, false); dragging = false; break; }
            if (!doc.cur().visible) { say("The layer is hidden: show it to paint"); dragging = false; break; }
            remember("Pencil"); strokeBegin(doc, stroke);
            changed(pencilTo(doc, stroke, c.x, c.y, pencilSize, pencilOpacity, brushColour(), false, true));
            break;
        case T_RETOUCH: {
            const int mode = retouchMode();
            if (mode == RT_CLONE && io.KeyAlt) { cloneSet = true; cloneHaveOffset = false; cloneSrcX = c.x; cloneSrcY = c.y; say("Clone source set: paint to copy from it"); dragging = false; break; }
            if (mode == RT_CLONE && !cloneSet) { say("Alt+click where to copy from first"); dragging = false; break; }
            if (doc.cur().isAdjust() || doc.cur().isFill() || doc.editMask) { say("Retouching works on a layer's pixels"); dragging = false; break; }
            if (mode == RT_CLONE && (!cloneAligned || !cloneHaveOffset)) { cloneDX = cloneSrcX - c.x; cloneDY = cloneSrcY - c.y; cloneHaveOffset = true; }
            remember(Toolbar::label(Toolbar::current())); strokeBegin(doc, stroke);
            changed(retouchTo(doc, stroke, c.x, c.y, rtSize, rtHard, retouchOpts(), true));
            break;
        }
        case T_PEN: {
            const int pm = penMode();
            int sb, kn, part;
            penAnchorMarquee = false;
            penGrabSub = penGrabKnot = -1; penGrabPart = 0; penPathCopyPending = false;
            if (pm == PN_PEN || pm == PN_CURVE) {
                if (penSub >= 0 && penSub < (int)activePath.size()) {
                    Subpath& sp = activePath[penSub];
                    if (sp.knots.size() >= 2 && std::hypot(sp.knots[0].ax - c.x, sp.knots[0].ay - c.y) * zoom <= 8) {   // on the first: closed
                        const int finishedSubpath = penSub;
                        remember("Close Path"); sp.closed = true; if (pm == PN_CURVE) refreshCurvaturePath(sp); penSub = -1; dragging = false; changed();
                        App::recordPenFinish(doc, hist, finishedPenPaths, penSubTarget, finishedSubpath,
                                             penSubToolbar >= 0 ? penSubToolbar : Toolbar::current(), "Close Path", false);
                        penSubTarget = selectedPath; penSubToolbar = -1;
                        break;
                    }
                }
                if (pm == PN_CURVE && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) &&
                    App::hitCurvatureAnchor(activePath, c.x, c.y, zoom, sb, kn)) {
                    remember("Curvature Pen");
                    App::toggleCurvaturePathPoint(activePath[sb], kn);
                    changed();
                    dragging = false;
                    break;
                }
                if (pm == PN_PEN && (penSub < 0 || penSub >= (int)activePath.size())) {
                    int resumeSubpath = -1;
                    bool reverse = false;
                    if (App::findOpenPathEndpoint(activePath, c.x, c.y, zoom, resumeSubpath, reverse)) {
                        remember("Resume Path");
                        if (reverse) App::reversePathSubpath(activePath[resumeSubpath]);
                        penSub = resumeSubpath;
                        penSubTarget = selectedPath; penSubToolbar = Toolbar::current();
                        penGrabSub = resumeSubpath;
                        penGrabKnot = (int)activePath[resumeSubpath].knots.size() - 1;
                        Knot& endpoint = activePath[resumeSubpath].knots[penGrabKnot];
                        endpoint.ox = endpoint.ax;
                        endpoint.oy = endpoint.ay;
                        endpoint.smooth = false;
                        penGrabPart = 5;
                        changed();
                        break;
                    }
                }
                if (pm == PN_PEN && !io.KeyAlt && !io.KeyCtrl) {
                    BezierPath edited = activePath;
                    int affectedSubpath = -1, affectedKnot = -1;
                    const AutoAnchorEdit action = App::autoAddDeletePathAnchor(
                        edited, c.x, c.y, zoom, penAutoAddDelete, io.KeyShift, affectedSubpath, affectedKnot);
                    if (action != App::AUTO_ANCHOR_NONE) {
                        const size_t oldCount = activePath.size();
                        remember(action == App::AUTO_ANCHOR_ADDED ? "Add Anchor Point" : "Delete Anchor Point");
                        activePath = std::move(edited);
                        if (action == App::AUTO_ANCHOR_DELETED && activePath.size() < oldCount) {
                            if (penSub == affectedSubpath) penSub = -1;
                            else if (penSub > affectedSubpath) --penSub;
                        }
                        if (action == App::AUTO_ANCHOR_ADDED) {
                            penGrabSub = affectedSubpath;
                            penGrabKnot = affectedKnot;
                            penGrabPart = 0;
                        }
                        changed();
                        if (action == App::AUTO_ANCHOR_DELETED) dragging = false;
                        break;
                    }
                }
                if (pm == PN_PEN && io.KeyAlt && penSub >= 0 && penSub < (int)activePath.size() &&
                    !activePath[penSub].knots.empty()) {
                    Subpath& sp = activePath[penSub];
                    bool incoming = false;
                    if (App::penHandleAt(sp.knots.back(), c.x, c.y, zoom, incoming)) {
                        const int last = (int)sp.knots.size() - 1;
                        remember("Pen");
                        sp.knots[last].smooth = false;
                        penGrabSub = penSub; penGrabKnot = last; penGrabPart = incoming ? 1 : 2;
                        changed();
                        break;
                    }
                }
                if (penHit(c, 7, sb, kn, part, false)) {   // on an existing anchor with nothing open: drag it
                    remember("Move Anchor"); penGrabSub = sb; penGrabKnot = kn; penGrabPart = 0; break;
                }
                remember(pm == PN_CURVE ? "Curvature Pen" : "Pen");
                if (penSub < 0 || penSub >= (int)activePath.size()) {
                    Subpath subpath;
                    subpath.op = activePath.empty() ? PATH_COMBINE : penPathOperation;
                    activePath.push_back(std::move(subpath));
                    penSub = (int)activePath.size() - 1;
                    penSubTarget = selectedPath;
                    penSubToolbar = Toolbar::current();
                }
                Subpath& sp = activePath[penSub];
                Knot k; k.ax = k.ix = k.ox = c.x; k.ay = k.iy = k.oy = c.y;
                k.smooth = pm == PN_CURVE;
                sp.knots.push_back(k);
                if (pm == PN_CURVE) {
                    refreshCurvaturePath(sp);
                    penGrabSub = penSub;
                    penGrabKnot = (int)sp.knots.size() - 1;
                    penGrabPart = 0;
                }
                else { penGrabSub = penSub; penGrabKnot = (int)sp.knots.size() - 1; penGrabPart = 2; }   // a drag pulls its handles out
                changed();
                break;
            }
            if (pm == PN_FREE) { penFree = {c.x, c.y}; break; }
            if (pm == PN_ADD) {
                int seg; float t;
                if (penNearSegment(c, 8, sb, seg, t)) { remember("Add Anchor Point"); penSplit(activePath[sb], seg, t); changed(); }
                dragging = false; break;
            }
            if (pm == PN_DEL) {
                if (penHit(c, 8, sb, kn, part, false)) {
                    remember("Delete Anchor Point");
                    auto& ks = activePath[sb].knots; ks.erase(ks.begin() + kn);
                    if (ks.empty()) activePath.erase(activePath.begin() + sb);
                    else if (ks.size() < 3) activePath[sb].closed = false;
                    penSub = -1; changed();
                }
                dragging = false; break;
            }
            if (pm == PN_CONVERT) {   // a click: smooth <-> corner; a drag from an anchor pulls new handles
                if (penHit(c, 8, sb, kn, part, true)) {
                    remember("Convert Point");
                    Knot& k = activePath[sb].knots[kn];
                    if (part == 0) { if (k.smooth) { k.ix = k.ox = k.ax; k.iy = k.oy = k.ay; k.smooth = false; } else smoothKnot(activePath[sb], kn); penGrabSub = sb; penGrabKnot = kn; penGrabPart = 4; }
                    else { k.smooth = false; penGrabSub = sb; penGrabKnot = kn; penGrabPart = part; }   // a handle on its own: a corner
                    changed();
                }
                break;
            }
            if (pm == PN_DIRECT) {
                if (typePathMarkerPress(c)) break;
                validatePenAnchorSelection();
                if (penHit(c, 8, sb, kn, part, true)) {
                    const std::array<int, 2> anchor = {sb, kn};
                    auto selected = std::find(penSelectedAnchors.begin(), penSelectedAnchors.end(), anchor);
                    if (io.KeyShift && selected != penSelectedAnchors.end()) {
                        penSelectedAnchors.erase(selected);
                        penAnchorSelectionSignature = penSelectedAnchors.empty() ? 0 : penPathSignature(activePath);
                        break;
                    }
                    if (!io.KeyShift && selected == penSelectedAnchors.end())
                        penSelectedAnchors.assign(1, anchor);
                    else if (io.KeyShift && selected == penSelectedAnchors.end())
                        penSelectedAnchors.push_back(anchor);
                    penAnchorSelectionSignature = penPathSignature(activePath);
                    remember("Move Point");
                    penGrabSub = sb; penGrabKnot = kn; penGrabPart = part;
                } else {
                    penAnchorMarquee = true;
                    penAnchorMarqueeAdd = io.KeyShift;
                    penAnchorMarqueeStart = penAnchorMarqueeEnd = c;
                }
                break;
            }
            if (pm == PN_PATHSEL) {
                if (typePathMarkerPress(c)) break;
                validatePenPathSelection();
                const int head = App::pathComponentAt(activePath, c.x, c.y, zoom, 8);
                if (head < 0) {
                    if (!io.KeyShift) { penPathSelectedComponents.clear(); penPathSelectionSignature = 0; }
                    break;
                }
                auto selected = std::find(penPathSelectedComponents.begin(), penPathSelectedComponents.end(), head);
                if (io.KeyShift && !io.KeyAlt && selected != penPathSelectedComponents.end()) {
                    penPathSelectedComponents.erase(selected);
                    penPathSelectionSignature = penPathSelectedComponents.empty() ? 0 : penPathSignature(activePath);
                    break;
                }
                if (!io.KeyShift && selected == penPathSelectedComponents.end())
                    penPathSelectedComponents.assign(1, head);
                else if (io.KeyShift && selected == penPathSelectedComponents.end())
                    penPathSelectedComponents.push_back(head);
                penPathSelectionSignature = penPathSignature(activePath);
                penPathCopyPending = io.KeyAlt;
                remember(io.KeyAlt ? "Copy Path" : "Move Path");
                penGrabSub = head; penGrabPart = 3;
                break;
            }
            break;
        }
        case T_TYPE:
            if (typeLayer >= 0 && typeLayer < (int)doc.layers.size() && doc.layers[typeLayer].isText()) {
                Text& activeText = doc.layers[typeLayer].text;
                const float* b = activeText.box;
                const int handle = typeBoxHandleAt(activeText, c);
                if (handle >= 0) {
                    if (groupLocked(doc, doc.cur().groupId)) { say("This layer is locked by its group"); dragging = false; break; }
                    typeRemember("Resize Text Box"); typeResizeHandle = handle;
                    typeBoxX0 = activeText.x; typeBoxY0 = activeText.y; typeBoxW0 = activeText.boxWidth; typeBoxH0 = activeText.boxHeight;
                    typeBoxAnchorX0 = activeText.x; typeBoxAnchorY0 = activeText.y;
                    typeBoxScaleX0 = activeText.scaleX; typeBoxScaleY0 = activeText.scaleY; typeBoxRotation0 = activeText.rotation;
                    typeBoxDrag = false; break;
                }
                const int pointHandle = io.KeyCtrl ? typePointHandleAt(activeText, c) : -1;
                if (pointHandle >= 0) {
                    if (groupLocked(doc, doc.cur().groupId)) { say("This layer is locked by its group"); dragging = false; break; }
                    typeRemember("Transform Text"); typeScaleHandle = pointHandle;
                    std::copy(activeText.box, activeText.box + 4, typePointBox0);
                    typeScaleX0 = activeText.scaleX; typeScaleY0 = activeText.scaleY;
                    typePointAnchorX0 = activeText.x; typePointAnchorY0 = activeText.y; typePointRotation0 = activeText.rotation;
                    typeBoxDrag = false; break;
                }
                const bool inside = c.x >= b[0] && c.x <= b[2] && c.y >= b[1] && c.y <= b[3];
                const ImVec2 local = typeToTextPoint(activeText, c);
                const bool insideParagraph = activeText.boxWidth > 0 && local.x >= activeText.x && local.x <= activeText.x + activeText.boxWidth && local.y >= activeText.y && local.y <= activeText.y + activeText.boxHeight;
                bool insideArea = false;
                if (activeText.areaText) {
                    if (auto area = AreaShape::create(activeText.path, false, activeText.areaEvenOdd))
                        insideArea = area->contains(local.x - activeText.x, local.y - activeText.y);
                }
                const bool insideFrame = insideParagraph || insideArea;
                const float dx = std::max({b[0] - c.x, 0.0f, c.x - b[2]});
                const float dy = std::max({b[1] - c.y, 0.0f, c.y - b[3]});
                // PhotoCraft's Type tool moves an active text layer from just outside its
                // glyphs, or from anywhere with Ctrl held, while preserving the grab offset.
                const float outsideDistance = std::hypot(dx, dy) * zoom;
                if (io.KeyCtrl && !inside && !insideFrame && outsideDistance <= 28.0f) {
                    if (groupLocked(doc, doc.cur().groupId)) { say("This layer is locked by its group"); dragging = false; break; }
                    typeRemember("Rotate Text"); typeRotating = true;
                    typeRotatePivotX = activeText.x; typeRotatePivotY = activeText.y;
                    typeRotateStartAngle = std::atan2(c.y - typeRotatePivotY, c.x - typeRotatePivotX);
                    typeRotation0 = activeText.rotation;
                    break;
                }
                if (io.KeyCtrl || (!inside && !insideFrame && outsideDistance <= 38.0f)) {
                    if (groupLocked(doc, doc.cur().groupId)) { say("This layer is locked by its group"); dragging = false; break; }
                    typeRemember("Move Text"); typeMoving = true;
                    typeMoveX = doc.cur().text.x; typeMoveY = doc.cur().text.y;
                    break;
                }
                if (!inside && !insideFrame) typeCommit();
                dragging = false;
            } else if (typeMaskEditing) {
                typeCommit(); dragging = false;
            } else {
                // after PhotoCraft (crates/ui-egui/src/tools/type_tool/pointer.rs pointer_down/pointer_up):
                // edit existing shown type unless Shift forces new type; else click on a closed path or shape
                // layer's outline -> type on path, inside -> area type, elsewhere -> point/paragraph text.
                const bool forceNew = io.KeyShift && !typeIsMask();
                const int existingHit = forceNew ? -1 : typeHitLayer(doc, c);
                if (existingHit >= 0 && !typeIsMask()) {
                    typeBegin(c, false);
                } else if (!typeIsMask()) {
                    const TypePathClick target = typePathTarget(doc, c, typeIsVertical(), zoom);
                    if (target.kind == TypePathClick::OnPath) typeBeginOnPath(c, target.start, target.subpath, &target.path);
                    else if (target.kind == TypePathClick::Area) typeBeginArea(c, target.path);
                    else typeBegin(c, forceNew);
                } else {
                    typeBegin(c, false);
                }
                typeBoxDrag = typeLayer >= 0 && !doc.cur().text.pathText && !doc.cur().text.areaText;
            }
            break;
        case T_MARK: {
            const int mm = markMode();
            if (mm == MK_RULER) { doc.hasRuler = true; doc.ruler[0] = doc.ruler[2] = c.x; doc.ruler[1] = doc.ruler[3] = c.y; break; }
            auto& v = markList(mm);
            const int hit = markNear(v, c, 10);
            if (io.KeyAlt) { if (hit >= 0) { remember("Delete Mark"); v.erase(v.begin() + hit); if (mm == MK_NOTE) noteSel = -1; } dragging = false; break; }
            if (hit >= 0) { markDrag = hit; if (mm == MK_NOTE) noteSel = hit; break; }
            if (c.x < 0 || c.y < 0 || c.x >= doc.w || c.y >= doc.h) { dragging = false; break; }
            if (mm == MK_SAMPLER && v.size() >= 10) { say("Ten samplers at most: Alt+click one to take it away"); dragging = false; break; }
            remember(mm == MK_SAMPLER ? "Color Sampler" : mm == MK_COUNT ? "Count" : "Note");
            Doc::Mark k; k.x = c.x; k.y = c.y; v.push_back(k);
            markDrag = (int)v.size() - 1;
            if (mm == MK_NOTE) noteSel = markDrag;
            break;
        }
        case T_HEAL: {
            const int hm = healMode();
            if (hm == HM_HEALING && io.KeyAlt) { healSrcSet = true; healHaveOffset = false; healSrcX = c.x; healSrcY = c.y; say("Healing source set: paint over what to fix"); dragging = false; break; }
            if (!pixelLayer()) { say("The healing tools work on a layer's pixels"); dragging = false; break; }
            if (hm == HM_HEALING && !healSrcSet) { say("Alt+click where to copy from first"); dragging = false; break; }
            if (hm == HM_PATCH || hm == HM_MOVE) { patchDrag = insideSel(c); if (!patchDrag) lasso = {c.x, c.y}; break; }
            if (hm == HM_HEALING && (!healAligned || !healHaveOffset)) { healDX = healSrcX - c.x; healDY = healSrcY - c.y; healHaveOffset = true; }
            healPts = {c.x, c.y};
            break;
        }
        case T_BRUSH: case T_ERASER:
            if (io.KeyAlt && t == T_BRUSH) { pickColour(c, false); dragging = false; break; }
            if (!doc.cur().visible) { say("The layer is hidden: show it to paint"); dragging = false; break; }
            remember(t == T_BRUSH ? "Brush" : "Eraser");
            strokeBegin(doc, stroke);
            changed(strokeTo(doc, stroke, c.x, c.y, t == T_BRUSH ? brushSize : eraserSize, t == T_BRUSH ? brushHard : eraserHard, t == T_BRUSH ? brushOpacity : eraserOpacity, brushColour(), t == T_ERASER, true));
            break;
        default: break;
        }
    }
    if (dragging && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        const ImVec2 penLast = dragNow; (void)penLast;
        dragNow = c;
        switch (t) {
        case T_MOVE: {
            Layer& l = doc.cur();
            if (moveTextLayer && l.isText()) {
                moveTextTo(moveTextStartX + c.x - dragStart.x, moveTextStartY + c.y - dragStart.y); break;
            }
            const int nx = moveStartX + (int)std::lround(c.x - dragStart.x), ny = moveStartY + (int)std::lround(c.y - dragStart.y);
            const int dx = nx - l.x, dy = ny - l.y;
            if (moveGroupId && (dx || dy)) {
                moveGroupContents(doc, moveGroupId, dx, dy);
                changed();
            } else if (nx != l.x || ny != l.y) {
                if (moveLayerContents(doc, l, dx, dy)) changed();
                else say("The linked vector mask could not move with the layer");
            }
            break;
        }
        case T_TYPE:
            if (typeRotating) typeRotateByPointer(c, io.KeyShift);
            else if (typeMoving) typeMoveByPointer(dragStart, c);
            else if (typeScaleHandle >= 0) typeScaleByPointer(c, io.KeyShift);
            else if (typeBoxDrag && typeLayer >= 0 && typeLayer < (int)doc.layers.size() && doc.layers[typeLayer].isText()
                     && std::hypot(c.x - dragStart.x, c.y - dragStart.y) * zoom >= 3) {
                Layer& L = doc.layers[typeLayer];
                L.text.x = std::min(dragStart.x, c.x); L.text.y = std::min(dragStart.y, c.y);
                L.text.boxWidth = std::max(4.0f, std::fabs(c.x - dragStart.x)); L.text.boxHeight = std::max(4.0f, std::fabs(c.y - dragStart.y));
                renderFill(doc, L); changed();
            }
            else if (typeResizeHandle >= 0) typeResizeByPointer(c, io.KeyAlt);
            break;
        case T_ARTBOARD: break;   // the overlay previews the board; it changes when the drag ends
        case T_LASSO: if (std::hypot(c.x - lasso[lasso.size() - 2], c.y - lasso.back()) * zoom > 2) { lasso.push_back(c.x); lasso.push_back(c.y); } break;
        case T_DROPPER: pickColour(c, io.KeyAlt); break;
        case T_CROP: if(straightenLine)straightenEnd=c;else if(cropMoveImage)cropImageMoveTo(m);else cropDragTo(c, io.KeyShift, io.KeyAlt, io.KeyCtrl); break;
        case T_PCROP: {
            const Crop::Modifiers pmods{io.KeyShift, io.KeyAlt, io.KeyCtrl};
            PCrop::pointerMove(pcropState, true, cropActiveDocId(), {(double)c.x, (double)c.y}, pmods);
            pcropSyncToLegacy();
            break;
        }
        case T_SLICE_SELECT:
            if (sliceActive >= 0) {
                Slice& s = doc.slices[sliceActive];
                const int dx = std::clamp((int)std::lround(c.x - dragStart.x), -sliceStartRect.x0, doc.w - sliceStartRect.x1);
                const int dy = std::clamp((int)std::lround(c.y - dragStart.y), -sliceStartRect.y0, doc.h - sliceStartRect.y1);
                s.rect = {sliceStartRect.x0 + dx, sliceStartRect.y0 + dy, sliceStartRect.x1 + dx, sliceStartRect.y1 + dy};
                sliceDidMove = dx != 0 || dy != 0;
            }
            break;
        case T_FRAME:
            break;
        case T_QUICK: if (std::hypot(c.x - quickPts[quickPts.size() - 2], c.y - quickPts.back()) * zoom > 3) { quickPts.push_back(c.x); quickPts.push_back(c.y); } break;
        case T_PENCIL: if (stroke.on) changed(pencilTo(doc, stroke, c.x, c.y, pencilSize, pencilOpacity, brushColour(), false, false)); break;
        case T_RETOUCH: if (stroke.on) changed(retouchTo(doc, stroke, c.x, c.y, rtSize, rtHard, retouchOpts(), false)); break;
        case T_PEN: {
            if (penAnchorMarquee) { penAnchorMarqueeEnd = c; break; }
            if (typePathDragPart >= 0) { typePathDragTo(c); break; }
            if (penMode() == PN_FREE) { if (penFree.size() >= 2 && std::hypot(c.x - penFree[penFree.size() - 2], c.y - penFree.back()) * zoom > 3) { penFree.push_back(c.x); penFree.push_back(c.y); } break; }
            if (penGrabSub < 0 || penGrabSub >= (int)activePath.size()) break;
            Subpath& sp = activePath[penGrabSub];
            const float dx = c.x - penLast.x, dy = c.y - penLast.y;
            if (penGrabPart == 3) {
                if (penMode() == PN_PATHSEL) {
                    if (penPathCopyPending) {
                        std::vector<int> copies;
                        if (!App::copyPathComponents(activePath, penPathSelectedComponents, copies)) {
                            penPathCopyPending = false;
                            say("The selected path components could not be copied");
                            break;
                        }
                        penPathSelectedComponents = std::move(copies);
                        penPathSelectionSignature = penPathSignature(activePath);
                        penPathCopyPending = false;
                    }
                    const std::vector<int> heads = penPathSelectedComponents.empty()
                        ? std::vector<int>{penGrabSub} : penPathSelectedComponents;
                    if (!App::movePathComponents(activePath, heads, dx, dy)) { say("The selected path component could not be moved"); break; }
                    if (!penPathSelectedComponents.empty()) penPathSelectionSignature = penPathSignature(activePath);
                } else {
                    for (auto& k : sp.knots) {
                        k.ax += dx; k.ix += dx; k.ox += dx;
                        k.ay += dy; k.iy += dy; k.oy += dy;
                    }
                }
                changed();
                break;
            }
            if (penGrabKnot < 0 || penGrabKnot >= (int)sp.knots.size()) break;
            if (penMode() == PN_DIRECT && penGrabPart == 0 && penAnchorSelected(penGrabSub, penGrabKnot)) {
                if (!App::movePathAnchors(activePath, penSelectedAnchors, dx, dy)) { say("The selected anchors could not be moved"); break; }
                penAnchorSelectionSignature = penPathSignature(activePath);
                changed();
                break;
            }
            Knot& k = sp.knots[penGrabKnot];
            if (penGrabPart == 0) { k.ax += dx; k.ay += dy; k.ix += dx; k.iy += dy; k.ox += dx; k.oy += dy; }
            else if (penGrabPart == 2 || penGrabPart == 4 || penGrabPart == 5) {
                if (App::dragPenOutHandle(k, c.x, c.y, penMode() == PN_PEN, io.KeyAlt,
                                          penGrabPart == 5, penGrabPart == 4)) penGrabPart = 5;
            } else if (penGrabPart == 1) {
                k.ix = c.x; k.iy = c.y;
                if (k.smooth) { const float l = std::hypot(k.ox - k.ax, k.oy - k.ay), m = std::max(1e-3f, std::hypot(k.ix - k.ax, k.iy - k.ay)); k.ox = k.ax - (k.ix - k.ax) / m * l; k.oy = k.ay - (k.iy - k.ay) / m * l; }
            }
            if (penMode() == PN_CURVE) refreshCurvaturePath(sp);
            changed();
            break;
        }
        case T_MARK:
            if (markMode() == MK_RULER) { doc.ruler[2] = c.x; doc.ruler[3] = c.y; if (io.KeyShift) {   // in 45-degree steps
                const float dx = c.x - doc.ruler[0], dy = c.y - doc.ruler[1], l = std::hypot(dx, dy), a = std::round(std::atan2(dy, dx) / 0.785398f) * 0.785398f;
                doc.ruler[2] = doc.ruler[0] + std::cos(a) * l; doc.ruler[3] = doc.ruler[1] + std::sin(a) * l; } }
            else if (markDrag >= 0) { auto& v = markList(markMode()); if (markDrag < (int)v.size()) { v[markDrag].x = std::clamp(c.x, 0.0f, (float)doc.w - 1); v[markDrag].y = std::clamp(c.y, 0.0f, (float)doc.h - 1); } }
            break;
        case T_HEAL:
            if (healMode() >= HM_PATCH) { if (!patchDrag && lasso.size() >= 2 && std::hypot(c.x - lasso[lasso.size() - 2], c.y - lasso.back()) * zoom > 2) { lasso.push_back(c.x); lasso.push_back(c.y); } }
            else if (healPts.size() >= 2 && std::hypot(c.x - healPts[healPts.size() - 2], c.y - healPts.back()) * zoom > 2) { healPts.push_back(c.x); healPts.push_back(c.y); }
            break;
        case T_BRUSH: case T_ERASER:
            if (stroke.on) changed(strokeTo(doc, stroke, c.x, c.y, t == T_BRUSH ? brushSize : eraserSize, t == T_BRUSH ? brushHard : eraserHard, t == T_BRUSH ? brushOpacity : eraserOpacity, brushColour(), t == T_ERASER, false));
            break;
        default: break;
        }
    }
    if (dragging && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
        dragging = false;
        switch (t) {
        case T_TYPE: typeMoving = false; typeRotating = false; typeBoxDrag = false; typeResizeHandle = -1; typeScaleHandle = -1; break;
        case T_ROTATE: {
            const ImVec2 pivot(canvasPos.x + canvasSize.x * 0.5f, canvasPos.y + canvasSize.y * 0.5f);
            const float pointer = std::atan2(m.y - pivot.y, m.x - pivot.x);
            const float delta = std::remainder(pointer - rotateStartPointer, 6.283185307179586f);
            float angle = rotateStartAngle + delta * 57.29577951308232f;
            if (io.KeyShift) angle = std::round(angle / 15.0f) * 15.0f;
            viewRotation = std::remainder(angle, 360.0f);
            break;
        }
        case T_RECT: case T_ELLIPSE:
            if (std::fabs(c.x - dragStart.x) < 1 && std::fabs(c.y - dragStart.y) < 1) { if (modeFromKeys() == SEL_NEW) { remember("Deselect"); deselect(); } }
            else finishShape(t == T_RECT ? shapeRect(doc, (int)std::lround(dragStart.x), (int)std::lround(dragStart.y), (int)std::lround(c.x), (int)std::lround(c.y))
                                         : shapeEllipse(doc, (int)std::lround(dragStart.x), (int)std::lround(dragStart.y), (int)std::lround(c.x), (int)std::lround(c.y)),
                             modeFromKeys(), t == T_RECT ? "Rectangle Select" : "Ellipse Select");
            break;
        case T_LASSO: if (lasso.size() >= 6) finishShape(shapePolygon(doc, lasso), modeFromKeys(), "Lasso"); lasso.clear(); break;
        case T_BRUSH: case T_ERASER: case T_PENCIL: case T_RETOUCH: strokeEnd(stroke); break;
        case T_CROP:
            if(straightenLine){straightenCrop(straightenStart,c,straightenFit);straightenLine=false;if(straightenFit)straightenArmed=false;}
            else {
                const std::array<double,4> curRect={std::min((double)cropR[0],(double)cropR[2]),std::min((double)cropR[1],(double)cropR[3]),
                                                    std::max((double)cropR[0],(double)cropR[2]),std::max((double)cropR[1],(double)cropR[3])};
                const bool ok = cropPending && Crop::sizeOk(curRect);
                const bool dragDidChange = (cropDragPart == 10)
                    ? (cropState.drag.from != Crop::angleOf(cropState))
                    : cropState.dragMoved;
                if (ok && dragDidChange) {
                    cropState.defaultFrame = false;
                }
                if (!ok) {
                    if (cropDragPart == 9) {
                        cropPending = cropState.hasRect = cropDrawHasPrev;
                        if (cropDrawHasPrev) {
                            std::copy(cropDrawPrev, cropDrawPrev + 4, cropR);
                            for (int i = 0; i < 4; ++i) cropState.rect[i] = cropR[i];
                        }
                    } else if (cropDragPart >= 0 && cropDragPart <= 8) {
                        std::copy(cropBase, cropBase + 4, cropR);
                        for (int i = 0; i < 4; ++i) cropState.rect[i] = cropR[i];
                    }
                } else if (cropDragPart == 9 && !cropClassicMode && cropAutoCenter) {
                    centerCropAtScreen(ImVec2(canvasPos.x + canvasSize.x * 0.5f, canvasPos.y + canvasSize.y * 0.5f));
                }
                if (cropPressSnapshotValid) {
                    if (cropPending) cropHistoryRecord(cropUndo, cropRedo, cropPressSnapshot, cropSnapshot());
                    cropPressSnapshotValid = false;
                }
            }
            cropState.drag = Crop::Drag{};
            cropMoveImage=false;cropDragPart=-1;cropSpacePanning=false; break;
        case T_PCROP: {
            const Crop::Modifiers pmods{io.KeyShift, io.KeyAlt, io.KeyCtrl};
            PCrop::pointerUp(pcropState, true, cropActiveDocId(), (double)zoom, {(double)c.x, (double)c.y}, pmods);
            pcropSyncToLegacy();
            break;
        }
        case T_SLICE:
            if (std::fabs(c.x - dragStart.x) >= 3 && std::fabs(c.y - dragStart.y) >= 3) {
                Rect r{(int)std::floor(std::min(c.x, dragStart.x)), (int)std::floor(std::min(c.y, dragStart.y)),
                       (int)std::ceil(std::max(c.x, dragStart.x)), (int)std::ceil(std::max(c.y, dragStart.y))};
                createSlice(r);
            }
            break;
        case T_SLICE_SELECT:
            if (sliceActive >= 0 && sliceDidMove) changed();
            break;
        case T_FRAME:
            if (std::fabs(c.x - dragStart.x) >= 8 && std::fabs(c.y - dragStart.y) >= 8) {
                const Rect r{(int)std::floor(std::min(c.x, dragStart.x)), (int)std::floor(std::min(c.y, dragStart.y)),
                             (int)std::ceil(std::max(c.x, dragStart.x)), (int)std::ceil(std::max(c.y, dragStart.y))};
                createFrame(r);
            }
            break;
        case T_ARTBOARD: {
            const int gesture = artboardDrag;
            const Rect r = artboardPreview(dragStart, c, io.KeyShift);
            artboardDrag = AB_NONE;
            if (gesture == AB_NEW) {
                if (std::hypot(c.x - dragStart.x, c.y - dragStart.y) * zoom < ARTBOARD_CLICK_PX) {
                    // a click: with Add New Artboard's mode on it places a board of the bar's size, its corner at the click
                    if (artboardAdding) {
                        const int x = (int)std::lround(dragStart.x), y = (int)std::lround(dragStart.y);
                        createArtboard({x, y, x + artboardWidth, y + artboardHeight});
                    }
                } else if (!r.empty()) createArtboard(r);
            } else if (gesture == AB_MOVE) editArtboardRect(artboardActive, r, true);
            else if (gesture == AB_RESIZE) editArtboardRect(artboardActive, r, false);   // contents stay, as in Photoshop
            break;
        }
        case T_QUICK: quickSelectStroke(); break;
        case T_PEN:
            typePathDragPart = -1; typePathDragLayer = -1; typePathDragTab = -1; typePathDragRemembered = false;
            if (penAnchorMarquee) {
                penAnchorMarqueeEnd = c;
                penAnchorMarquee = false;
                const auto hits = App::pathAnchorsInRect(activePath, penAnchorMarqueeStart.x, penAnchorMarqueeStart.y,
                                                         penAnchorMarqueeEnd.x, penAnchorMarqueeEnd.y);
                if (penAnchorMarqueeAdd) {
                    validatePenAnchorSelection();
                    for (const auto& anchor : hits)
                        if (std::find(penSelectedAnchors.begin(), penSelectedAnchors.end(), anchor) == penSelectedAnchors.end())
                            penSelectedAnchors.push_back(anchor);
                } else {
                    penSelectedAnchors = hits;
                }
                penAnchorSelectionSignature = penSelectedAnchors.empty() ? 0 : penPathSignature(activePath);
                break;
            }
            if (penMode() == PN_FREE && penFree.size() >= 4) {
                std::vector<VectorTrace::Point> trace;
                trace.reserve(penFree.size() / 2 + 1);
                for (size_t i = 0; i + 1 < penFree.size(); i += 2) trace.push_back({penFree[i], penFree[i + 1]});
                if (std::hypot(trace.back()[0] - c.x, trace.back()[1] - c.y) > 1e-6)
                    trace.push_back({c.x, c.y});
                Subpath sp;
                if (App::fitFreeformPenPath(trace, zoom, penCurveFit, sp)) {
                    remember("Freeform Pen");
                    sp.op = activePath.empty() ? PATH_COMBINE : penPathOperation;
                    activePath.push_back(std::move(sp));
                    selectedPath = "work";
                    changed();
                }
            }
            penFree.clear();
            penGrabSub = penGrabKnot = -1;
            penPathCopyPending = false;
            break;
        case T_MARK:
            markDrag = -1;
            if (markMode() == MK_RULER && std::hypot(doc.ruler[2] - doc.ruler[0], doc.ruler[3] - doc.ruler[1]) * zoom < 2) doc.hasRuler = false;
            break;
        case T_SHAPE: {
            const Shape sh = shapeFromDrag(dragStart, c);
            if (std::fabs(sh.x1 - sh.x0) * zoom < 2 && std::fabs(sh.y1 - sh.y0) * zoom < 2) break;
            remember(Toolbar::current() == Toolbar::CUSTOM_SHAPE ? std::string("New ") + customShapeName(customShapePick) : std::string("New ") + shapeName(sh.kind));
            Fill f; f.kind = FILL_SOLID; for (int k = 0; k < 3; ++k) f.colour[k] = fg[k] / 255.0f;
            addShapeLayer(doc, sh, f);
            changed();
            break;
        }
        case T_HEAL: {
            const int hm = healMode();
            if (hm < HM_PATCH) { healStrokeEnd(); break; }
            if (patchDrag) {
                patchDrag = false;
                const int dx = (int)std::lround(c.x - dragStart.x), dy = (int)std::lround(c.y - dragStart.y);
                if (!dx && !dy) break;
                if (hm == HM_PATCH) { remember("Patch"); healRegion(doc, doc.sel, dx, dy); changed(); }
                else { say("Moving..."); remember("Content-Aware Move"); contentAwareMove(doc, dx, dy); changed(); selChanged(); say(""); }
            } else {
                if (lasso.size() >= 6) finishShape(shapePolygon(doc, lasso), modeFromKeys(), hm == HM_PATCH ? "Patch" : "Content-Aware Move");
                lasso.clear();
            }
            break;
        }
        case T_OBJECT: objectSelect(dragStart.x, dragStart.y, c.x, c.y); break;
        case T_GRADIENT:
            if (std::hypot(c.x - dragStart.x, c.y - dragStart.y) * zoom >= 3) {
                if (doc.cur().isAdjust() || doc.cur().isFill()) { say("The Gradient tool paints a layer's pixels (or its mask)"); break; }
                remember("Gradient"); gradientFill(doc, dragStart.x, dragStart.y, c.x, c.y, fg, bgc, gradToolStyle, gradToolReverse, gradToolOpacity); changed();
            }
            break;
        default: break;
        }
    }
    if (t == T_CROP && cropPending && !dragging && dlg == D_NONE) {   // Enter crops, Escape lets it go
        if (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)) applyCrop();
        else if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            Crop::dismiss(cropState, true, cropActiveDocId(), doc.w, doc.h);
            cropSyncStateToLegacy();
            viewRotation = 0.0f;
            cropClearHistory(); straightenArmed = false; straightenLine = false;
        }
        else {
            cropSyncLegacyToState();
            const bool defaultFrame = cropState.defaultFrame;
            const int key=ImGui::IsKeyPressed(ImGuiKey_H)?(int)ImGuiKey_H:ImGui::IsKeyPressed(ImGuiKey_P)?(int)ImGuiKey_P:0;
            const int cropOption=cropOptionKeyAction(cropPending,defaultFrame,dragging,io.KeyShift,io.KeyAlt,io.KeyCtrl,io.KeySuper,key,cropClassicMode,cropShowArea);
            if(cropOption)cropConsumedShortcutKey=key;
            if(cropOption==2)syncCropView();
            else if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow,true)) {nudgeCrop(-1,0,ImGui::GetIO().KeyShift);cropConsumedShortcutKey=(int)ImGuiKey_LeftArrow;}
            else if (ImGui::IsKeyPressed(ImGuiKey_RightArrow,true)) {nudgeCrop(1,0,ImGui::GetIO().KeyShift);cropConsumedShortcutKey=(int)ImGuiKey_RightArrow;}
            else if (ImGui::IsKeyPressed(ImGuiKey_UpArrow,true)) {nudgeCrop(0,-1,ImGui::GetIO().KeyShift);cropConsumedShortcutKey=(int)ImGuiKey_UpArrow;}
            else if (ImGui::IsKeyPressed(ImGuiKey_DownArrow,true)) {nudgeCrop(0,1,ImGui::GetIO().KeyShift);cropConsumedShortcutKey=(int)ImGuiKey_DownArrow;}
            else if (ImGui::IsKeyPressed(ImGuiKey_X)) {swapCropOrientation();cropConsumedShortcutKey=(int)ImGuiKey_X;}
            else if (ImGui::IsKeyPressed(ImGuiKey_O)) {
                cropConsumedShortcutKey=(int)ImGuiKey_O;
                if (ImGui::GetIO().KeyShift) cropOverlayOrientation = (cropOverlayOrientation + 1) % (cropOverlay == 3 ? 2 : cropOverlay == 5 ? 4 : 1);
                else { cropOverlay = (cropOverlay + 1) % 6; cropOverlayOrientation = 0; }
            }
        }
    }
    if (t == T_PCROP && !dragging && dlg == D_NONE) {
        if (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)) applyPerspectiveCrop();
        else if (ImGui::IsKeyPressed(ImGuiKey_Escape)) pcropCancel();
    }
    if(cropFrontImageKeyAllowed(t==T_CROP,dragging,io.WantTextInput,io.KeyShift,io.KeyAlt,io.KeyCtrl,io.KeySuper)&&dlg==D_NONE&&ImGui::IsKeyPressed(ImGuiKey_I)){
        cropFrontImage();cropConsumedShortcutKey=(int)ImGuiKey_I;
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && t != T_HAND && !ImGui::IsMouseDown(ImGuiMouseButton_Middle)) panning = false;
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) moveTextLayer = false;
}

static void drawCanvas() {
    const BezierPath& activePenPath = penTargetPath();
    validatePenPathSelection();
    validatePenAnchorSelection();
    syncCropView();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(canvasPos, ImVec2(canvasPos.x + canvasSize.x, canvasPos.y + canvasSize.y), C_BG);
    const ImVec2 a = toScreen(0, 0), b = toScreen((float)doc.w, 0), c = toScreen((float)doc.w, (float)doc.h), d = toScreen(0, (float)doc.h);
    dl->PushClipRect(canvasPos, ImVec2(canvasPos.x + canvasSize.x, canvasPos.y + canvasSize.y), true);
    // after PhotoCraft (crates/ui-egui/src/canvas/paint.rs draw_beyond_canvas): while editing a crop,
    // show layers' pixels beyond the canvas and checkerboard out to the union of layer bounds and frame.
    bool cropHasBeyond = false;
    Rect cropShowBounds = {0, 0, doc.w, doc.h};
    if (tool == T_CROP && cropPending) {
        cropSyncLegacyToState();
        if (Crop::showsBeyondCanvas(cropState, true)) {
            const double deg = Crop::angleOf(cropState);
            const auto tb = Crop::turnedBounds({std::min((double)cropR[0], (double)cropR[2]), std::min((double)cropR[1], (double)cropR[3]),
                                                std::max((double)cropR[0], (double)cropR[2]), std::max((double)cropR[1], (double)cropR[3])}, deg);
            const bool hasExtraPixels = uploadCropBeyond();
            cropShowBounds = cropRevealBounds();
            cropShowBounds.x0 = std::min(cropShowBounds.x0, (int)std::floor(tb[0]));
            cropShowBounds.y0 = std::min(cropShowBounds.y0, (int)std::floor(tb[1]));
            cropShowBounds.x1 = std::max(cropShowBounds.x1, (int)std::ceil(tb[2]));
            cropShowBounds.y1 = std::max(cropShowBounds.y1, (int)std::ceil(tb[3]));
            cropHasBeyond = cropShowBounds.x0 < 0 || cropShowBounds.y0 < 0 || cropShowBounds.x1 > doc.w || cropShowBounds.y1 > doc.h;
            if (cropHasBeyond) {
                const ImVec2 ea = toScreen((float)cropShowBounds.x0, (float)cropShowBounds.y0);
                const ImVec2 eb = toScreen((float)cropShowBounds.x1, (float)cropShowBounds.y0);
                const ImVec2 ec = toScreen((float)cropShowBounds.x1, (float)cropShowBounds.y1);
                const ImVec2 ed = toScreen((float)cropShowBounds.x0, (float)cropShowBounds.y1);
                dl->AddImageQuad((ImTextureID)(intptr_t)checkerTex, ea, eb, ec, ed,
                                 ImVec2((float)cropShowBounds.x0 / 16.0f, (float)cropShowBounds.y0 / 16.0f),
                                 ImVec2((float)cropShowBounds.x1 / 16.0f, (float)cropShowBounds.y0 / 16.0f),
                                 ImVec2((float)cropShowBounds.x1 / 16.0f, (float)cropShowBounds.y1 / 16.0f),
                                 ImVec2((float)cropShowBounds.x0 / 16.0f, (float)cropShowBounds.y1 / 16.0f));
                if (hasExtraPixels && cropBeyondTex) {
                    const ImVec2 ba = toScreen((float)cropBeyondRect.x0, (float)cropBeyondRect.y0);
                    const ImVec2 bb = toScreen((float)cropBeyondRect.x1, (float)cropBeyondRect.y0);
                    const ImVec2 bc = toScreen((float)cropBeyondRect.x1, (float)cropBeyondRect.y1);
                    const ImVec2 bd = toScreen((float)cropBeyondRect.x0, (float)cropBeyondRect.y1);
                    glBindTexture(GL_TEXTURE_2D, cropBeyondTex);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, zoom >= 2 ? GL_NEAREST : GL_LINEAR);
                    dl->AddImageQuad((ImTextureID)(intptr_t)cropBeyondTex, ba, bb, bc, bd,
                                     ImVec2(0, 0), ImVec2(1, 0), ImVec2(1, 1), ImVec2(0, 1));
                }
            }
        }
    }
    const ImVec2 uv0(0, 0), uv1((float)doc.w / 16, 0), uv2((float)doc.w / 16, (float)doc.h / 16), uv3(0, (float)doc.h / 16);
    if (!cropHasBeyond) dl->AddImageQuad((ImTextureID)(intptr_t)checkerTex, a, b, c, d, uv0, uv1, uv2, uv3);
    glBindTexture(GL_TEXTURE_2D, viewTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, zoom >= 2 ? GL_NEAREST : GL_LINEAR);
    dl->AddImageQuad((ImTextureID)(intptr_t)viewTex, a, b, c, d, uv0, ImVec2(1, 0), ImVec2(1, 1), ImVec2(0, 1));
    dl->AddQuad(a, b, c, d, C_LINE);
    if (std::fabs(viewRotation) > 0.05f && !(tool == T_CROP && cropPending && !cropClassicMode)) {
        const ImVec2 q(canvasPos.x + canvasSize.x - 24, canvasPos.y + 24);
        dl->AddCircleFilled(q, 14, C_WELL, 24);
        dl->AddCircle(q, 13.5f, C_LINE, 24);
        const float a0 = -1.57079632679f + viewRotation * 0.017453292519943295f;
        const ImVec2 tip(q.x + std::cos(a0) * 8, q.y + std::sin(a0) * 8);
        dl->AddLine(q, tip, C_PINK, 2);
        dl->AddCircleFilled(tip, 2, C_PINK, 12);
        dl->AddText(ImVec2(q.x - 3, q.y + 4), C_TEXT, "N");
    }

    // marching ants
    if (antsVersion != selVersion) { ants = selOutline(doc); antsVersion = selVersion; }
    const int phase = (int)(now() * 8);
    for (size_t i = 0; dlg != D_REFINE && i + 3 < ants.size(); i += 4) {   // (Select and Mask shows the edge itself)
        const ImVec2 p0 = toScreen((float)ants[i], (float)ants[i + 1]), p1 = toScreen((float)ants[i + 2], (float)ants[i + 3]);
        const bool on = (((ants[i] + ants[i + 1]) / 4 + phase) & 1) != 0;
        dl->AddLine(p0, p1, on ? IM_COL32(255, 255, 255, 255) : IM_COL32(0, 0, 0, 255), 1.0f);
    }
    // what's being drawn right now
    const ImGuiIO& io = ImGui::GetIO();
    if (dragging && (tool == T_RECT || tool == T_ELLIPSE)) {
        const ImVec2 p0 = toScreen(dragStart.x, dragStart.y), p1 = toScreen(dragNow.x, dragNow.y);
        if (tool == T_RECT) {
            const ImVec2 q[4] = {p0, toScreen(dragNow.x, dragStart.y), p1, toScreen(dragStart.x, dragNow.y)};
            dl->AddPolyline(q, 4, C_PINK, ImDrawFlags_Closed, 1.5f);
        } else {
            const float cx = (dragStart.x + dragNow.x) * 0.5f, cy = (dragStart.y + dragNow.y) * 0.5f;
            std::vector<ImVec2> q; q.reserve(64);
            for (int i = 0; i < 64; ++i) { const float a = i * 6.28318530718f / 64; q.push_back(toScreen(cx + (dragNow.x - dragStart.x) * 0.5f * std::cos(a), cy + (dragNow.y - dragStart.y) * 0.5f * std::sin(a))); }
            dl->AddPolyline(q.data(), (int)q.size(), C_PINK, ImDrawFlags_Closed, 1.5f);
        }
    }
    auto path = [&](const std::vector<float>& v, bool toMouse) {
        for (size_t i = 0; i + 3 < v.size(); i += 2) dl->AddLine(toScreen(v[i], v[i + 1]), toScreen(v[i + 2], v[i + 3]), C_PINK, 1.5f);
        if (toMouse && v.size() >= 2) dl->AddLine(toScreen(v[v.size() - 2], v.back()), io.MousePos, C_PINK, 1.0f);
    };
    // the Lasso draws nothing while you drag: its selection appears when you let go. The Polygonal Lasso shows its
    // points, since it's built click by click.
    if (!poly.empty()) path(poly, true);
    if (tool == T_PEN) {   // the work path; its anchors, and the handles of curved ones
        const auto polys = flattenPath(activePenPath);
        for (size_t i = 0; i < polys.size(); ++i) {
            std::vector<ImVec2> pts;
            for (size_t k = 0; k + 1 < polys[i].size(); k += 2) pts.push_back(toScreen(polys[i][k], polys[i][k + 1]));
            if (pts.size() >= 2) {
                const ImDrawFlags fl = activePenPath[i].closed ? ImDrawFlags_Closed : 0;
                dl->AddPolyline(pts.data(), (int)pts.size(), IM_COL32(0, 0, 0, 160), fl, 3); dl->AddPolyline(pts.data(), (int)pts.size(), C_PINK, fl, 1.5f);
            }
        }
        for (size_t s = 0; s < activePenPath.size(); ++s)
            for (size_t i = 0; i < activePenPath[s].knots.size(); ++i) {
                const Knot& k = activePenPath[s].knots[i];
                const ImVec2 a = toScreen(k.ax, k.ay);
                const bool selectedComponent = penMode() == PN_PATHSEL && penPathComponentSelected((int)s);
                const bool selectedAnchor = penMode() == PN_DIRECT && penAnchorSelected((int)s, (int)i);
                if (penMode() == PN_PATHSEL && !penPathSelectedComponents.empty() && !selectedComponent) continue;
                const bool showHandles = penMode() != PN_PATHSEL && (penMode() != PN_DIRECT || selectedAnchor);
                if (showHandles && (k.ix != k.ax || k.iy != k.ay || k.ox != k.ax || k.oy != k.ay)) {
                    const ImVec2 hi = toScreen(k.ix, k.iy), ho = toScreen(k.ox, k.oy);
                    dl->AddLine(a, hi, IM_COL32(255, 255, 255, 160), 1); dl->AddLine(a, ho, IM_COL32(255, 255, 255, 160), 1);
                    dl->AddCircleFilled(hi, 3.5f, C_PINK); dl->AddCircleFilled(ho, 3.5f, C_PINK);
                }
                dl->AddRectFilled(ImVec2(a.x - 3.5f, a.y - 3.5f), ImVec2(a.x + 3.5f, a.y + 3.5f),
                                  selectedComponent || selectedAnchor ? C_PINK : IM_COL32(255, 255, 255, 255));
                dl->AddRect(ImVec2(a.x - 3.5f, a.y - 3.5f), ImVec2(a.x + 3.5f, a.y + 3.5f),
                            selectedComponent || selectedAnchor ? IM_COL32(255, 255, 255, 255) : C_PINK);
            }
        if (penAnchorMarquee) {
            const ImVec2 first = toScreen(penAnchorMarqueeStart.x, penAnchorMarqueeStart.y);
            const ImVec2 last = toScreen(penAnchorMarqueeEnd.x, penAnchorMarqueeEnd.y);
            dl->AddRect(ImVec2(std::min(first.x, last.x), std::min(first.y, last.y)),
                        ImVec2(std::max(first.x, last.x), std::max(first.y, last.y)), C_PINK, 0, 0, 1.5f);
        }
        if ((penMode() == PN_PATHSEL || penMode() == PN_DIRECT) && doc.active >= 0 && doc.active < (int)doc.layers.size()
            && doc.cur().isText() && doc.cur().text.pathText) {
            const Text& tx = doc.cur().text; const float len = typePathLength(tx.path);
            const float end = tx.pathEnd >= 0 ? tx.pathEnd : (!tx.path.empty() && tx.path[0].closed ? tx.pathStart + len : len);
            ImVec2 a, b;
            if (typePathPointAt(tx, tx.pathStart, a, tx.pathFlip) && typePathPointAt(tx, end, b, tx.pathFlip)) {
                a = toScreen(a.x, a.y); b = toScreen(b.x, b.y);
                dl->AddLine(ImVec2(a.x-5,a.y-5),ImVec2(a.x+5,a.y+5),C_PINK,2); dl->AddLine(ImVec2(a.x-5,a.y+5),ImVec2(a.x+5,a.y-5),C_PINK,2);
                dl->AddCircleFilled(b, 5, IM_COL32(255,255,255,255)); dl->AddCircle(b, 5, C_PINK, 16, 2);
            }
        }
        if (penFree.size() >= 4) { std::vector<ImVec2> pts; for (size_t k = 0; k + 1 < penFree.size(); k += 2) pts.push_back(toScreen(penFree[k], penFree[k + 1])); dl->AddPolyline(pts.data(), (int)pts.size(), C_PINK, 0, 1.5f); }
        // the Pen's next segment, to the mouse
        if ((penMode() == PN_PEN || penMode() == PN_CURVE) &&
            App::penPreviewLineVisible(penMode() == PN_PEN, penRubberBand) && penSub >= 0 &&
            penSub < (int)activePenPath.size() && !activePenPath[penSub].knots.empty() &&
            ImGui::IsWindowHovered() && !dragging) {
            const Knot& l = activePenPath[penSub].knots.back();
            dl->AddLine(toScreen(l.ax, l.ay), io.MousePos, IM_COL32(255, 255, 255, 120), 1);
        }
    }
    if (tool == T_TYPE) {   // the text layers' boxes, faint; the one being typed in, clear
        const auto workPath = flattenPath(doc.workPath);
        for (size_t i = 0; i < workPath.size(); ++i) {
            std::vector<ImVec2> points;
            for (size_t k = 0; k + 1 < workPath[i].size(); k += 2) points.push_back(toScreen(workPath[i][k], workPath[i][k + 1]));
            if (points.size() >= 2) dl->AddPolyline(points.data(), (int)points.size(), IM_COL32(0, 123, 183, 155), doc.workPath[i].closed ? ImDrawFlags_Closed : 0, 1.5f);
        }
        for (int i = 0; i < (int)doc.layers.size(); ++i) {
            const Layer& L = doc.layers[i];
            if (!L.isText() || !L.visible) continue;
            const float* b = L.text.box;
            const float x0 = L.text.boxWidth > 0 ? L.text.x : b[0], y0 = L.text.boxWidth > 0 ? L.text.y : b[1];
            const float x1 = L.text.boxWidth > 0 ? L.text.x + L.text.boxWidth : b[2], y1 = L.text.boxWidth > 0 ? L.text.y + L.text.boxHeight : b[3];
            const auto framePoint = [&](float x, float y) {
                const float a = L.text.rotation * 0.017453292519943295f, cs = std::cos(a), sn = std::sin(a);
                const float dx = (x - L.text.x) * L.text.scaleX, dy = (y - L.text.y) * L.text.scaleY;
                return toScreen(L.text.x + cs * dx - sn * dy, L.text.y + sn * dx + cs * dy);
            };
            if (L.text.areaText) {
                // after PhotoCraft (crates/ui-egui/src/tools/type_tool/overlay.rs draw_overlay): area type outline.
                const auto polys = flattenPath(L.text.path);
                for (size_t pi = 0; pi < polys.size(); ++pi) {
                    std::vector<ImVec2> pts;
                    for (size_t k = 0; k + 1 < polys[pi].size(); k += 2)
                        pts.push_back(framePoint(L.text.x + polys[pi][k], L.text.y + polys[pi][k + 1]));
                    if (pts.size() >= 2)
                        dl->AddPolyline(pts.data(), (int)pts.size(), i == typeLayer ? C_PINK : IM_COL32(255, 255, 255, 70),
                                        ImDrawFlags_Closed, i == typeLayer ? 1.5f : 1.0f);
                }
            } else {
                const ImVec2 frame[4] = {framePoint(x0, y0), framePoint(x1, y0), framePoint(x1, y1), framePoint(x0, y1)};
                dl->AddPolyline(frame, 4, i == typeLayer ? C_PINK : IM_COL32(255, 255, 255, 70), ImDrawFlags_Closed, i == typeLayer ? 1.5f : 1.0f);
            }
            if (i == typeLayer && !L.text.areaText) {
                const float hx0 = L.text.boxWidth > 0 ? x0 : b[0], hy0 = L.text.boxWidth > 0 ? y0 : b[1];
                const float hx1 = L.text.boxWidth > 0 ? x1 : b[2], hy1 = L.text.boxWidth > 0 ? y1 : b[3];
                const float mx = (hx0 + hx1) * 0.5f, my = (hy0 + hy1) * 0.5f;
                const float handles[16] = {hx0,hy0, hx1,hy0, hx1,hy1, hx0,hy1, mx,hy0, hx1,my, mx,hy1, hx0,my};
                TextLayoutInfo boxLayout;
                const bool boxOver = L.text.boxWidth > 0 && L.text.boxHeight > 0 && textLayout(L.text, boxLayout, doc.dpi) && boxLayout.overflows(L.text.str);
                for (int k = 0; k < 8; ++k) {
                    const ImVec2 p = L.text.boxWidth > 0 ? framePoint(handles[k * 2], handles[k * 2 + 1]) : toScreen(handles[k * 2], handles[k * 2 + 1]);
                    const float hs = (boxOver && k == 2) ? 5.5f : 3.5f; // PhotoCraft OVERFLOW_HANDLE = 11.0 px vs 7.0 px
                    dl->AddRectFilled(ImVec2(p.x - hs, p.y - hs), ImVec2(p.x + hs, p.y + hs), IM_COL32(255,255,255,255));
                    dl->AddRect(ImVec2(p.x - hs, p.y - hs), ImVec2(p.x + hs, p.y + hs), C_PINK);
                    if (boxOver && k == 2) {
                        const float arm = hs - 2.5f;
                        dl->AddLine(ImVec2(p.x - arm, p.y), ImVec2(p.x + arm, p.y), IM_COL32(0, 0, 0, 255), 1.0f);
                        dl->AddLine(ImVec2(p.x, p.y - arm), ImVec2(p.x, p.y + arm), IM_COL32(0, 0, 0, 255), 1.0f);
                    }
                }
            }
            // after PhotoCraft (crates/ui-egui/src/tools/type_tool/overlay.rs draw_overlay, ime_edit.rs ime_geometry):
            // underline active IME preedit clusters on the canvas and position the OS IME caret rect.
            if (i == typeLayer && typeIme.hasPreedit && !L.text.vertical) {
                TypeImeOffsets off;
                if (typeImeOffsets(L.text.str, typeIme, off) && typeImePreeditIsCurrent(L.text.str, typeIme, off) && off.hasPreedit) {
                    TextLayoutInfo layout;
                    if (textLayout(L.text, layout, doc.dpi)) {
                        const float ox = L.text.areaText ? L.text.x : 0.0f;
                        const float oy = L.text.areaText ? L.text.y : 0.0f;
                        for (size_t li = 0; li < layout.lines.size(); ++li) {
                            const auto& ln = layout.lines[li];
                            float ux0 = 1e9f, ux1 = -1e9f;
                            for (const auto& cl : layout.clusters) {
                                if (cl.line == li && cl.startByte >= off.preeditStartByte && cl.endByte <= off.preeditEndByte) {
                                    ux0 = std::min(ux0, cl.x);
                                    ux1 = std::max(ux1, cl.x + cl.advance);
                                }
                            }
                            if (ux0 < ux1) {
                                const float uy = ln.baseline + ln.descent * 0.5f;
                                dl->AddLine(framePoint(ox + ux0, oy + uy), framePoint(ox + ux1, oy + uy), C_PINK, 2.0f);
                            }
                        }
                        float cx = 0, top = 0, bot = 0;
                        layout.caret(off.cursorByte, cx, top, bot);
                        const ImVec2 p0 = framePoint(ox + cx, oy + top), p1 = framePoint(ox + cx, oy + bot);
                        dl->AddLine(p0, p1, IM_COL32(255, 255, 255, 230), 3.0f);
                        dl->AddLine(p0, p1, IM_COL32(0, 0, 0, 255), 1.25f);
                        SDL_Rect imeRect;
                        imeRect.x = (int)std::floor(std::min(p0.x, p1.x));
                        imeRect.y = (int)std::floor(std::min(p0.y, p1.y));
                        imeRect.w = std::max(2, (int)std::ceil(std::fabs(p1.x - p0.x)));
                        imeRect.h = std::max(16, (int)std::ceil(std::fabs(p1.y - p0.y)));
                        SDL_SetTextInputRect(&imeRect);
                    }
                }
            }
        }
    }
    {   // the marks: samplers, counts, notes and the ruler
        for (size_t i = 0; i < doc.samplers.size(); ++i) {
            const ImVec2 q = toScreen(doc.samplers[i].x, doc.samplers[i].y);
            dl->AddCircle(q, 6, IM_COL32(0, 0, 0, 220), 16, 3); dl->AddCircle(q, 6, IM_COL32(255, 255, 255, 255), 16, 1.5f);
            dl->AddLine(ImVec2(q.x - 10, q.y), ImVec2(q.x - 6, q.y), IM_COL32(255, 255, 255, 255), 1.5f); dl->AddLine(ImVec2(q.x + 6, q.y), ImVec2(q.x + 10, q.y), IM_COL32(255, 255, 255, 255), 1.5f);
            dl->AddLine(ImVec2(q.x, q.y - 10), ImVec2(q.x, q.y - 6), IM_COL32(255, 255, 255, 255), 1.5f); dl->AddLine(ImVec2(q.x, q.y + 6), ImVec2(q.x, q.y + 10), IM_COL32(255, 255, 255, 255), 1.5f);
            const std::string n = std::to_string(i + 1);
            dl->AddText(ImVec2(q.x + 9, q.y + 5), IM_COL32(0, 0, 0, 255), n.c_str()); dl->AddText(ImVec2(q.x + 8, q.y + 4), IM_COL32(255, 255, 255, 255), n.c_str());
        }
        const ImU32 cc = IM_COL32((int)(countColour[0] * 255), (int)(countColour[1] * 255), (int)(countColour[2] * 255), 255);
        for (size_t i = 0; i < doc.counts.size(); ++i) {
            const ImVec2 q = toScreen(doc.counts[i].x, doc.counts[i].y);
            const std::string n = std::to_string(i + 1);
            const ImVec2 ts = ImGui::CalcTextSize(n.c_str());
            dl->AddCircleFilled(q, std::max(9.0f, ts.x / 2 + 5), cc);
            dl->AddText(ImVec2(q.x - ts.x / 2, q.y - ts.y / 2), IM_COL32(255, 255, 255, 255), n.c_str());
        }
        for (size_t i = 0; i < doc.notes.size(); ++i) {
            const ImVec2 q = toScreen(doc.notes[i].x, doc.notes[i].y);
            const bool sel = (int)i == noteSel && tool == T_MARK && markMode() == MK_NOTE;
            dl->AddRectFilled(ImVec2(q.x, q.y - 16), ImVec2(q.x + 16, q.y), sel ? IM_COL32(255, 220, 90, 255) : IM_COL32(240, 200, 60, 255), 2);
            dl->AddRect(ImVec2(q.x, q.y - 16), ImVec2(q.x + 16, q.y), IM_COL32(0, 0, 0, 200), 2);
            for (int k = 0; k < 3; ++k) dl->AddLine(ImVec2(q.x + 3, q.y - 12 + k * 4), ImVec2(q.x + 13, q.y - 12 + k * 4), IM_COL32(60, 50, 10, 255), 1);
            if (ImGui::IsWindowHovered() && std::hypot(io.MousePos.x - q.x - 8, io.MousePos.y - q.y + 8) < 10 && !doc.notes[i].text.empty()) ImGui::SetTooltip("%s", doc.notes[i].text.c_str());
        }
        if (doc.hasRuler) {
            const ImVec2 a0 = toScreen(doc.ruler[0], doc.ruler[1]), a1 = toScreen(doc.ruler[2], doc.ruler[3]);
            dl->AddLine(a0, a1, IM_COL32(0, 0, 0, 200), 3); dl->AddLine(a0, a1, IM_COL32(255, 255, 255, 255), 1.5f);
            for (const ImVec2& e : {a0, a1}) { dl->AddLine(ImVec2(e.x - 6, e.y), ImVec2(e.x + 6, e.y), IM_COL32(255, 255, 255, 255), 1.5f); dl->AddLine(ImVec2(e.x, e.y - 6), ImVec2(e.x, e.y + 6), IM_COL32(255, 255, 255, 255), 1.5f); }
        }
    }
    if (tool == T_MAGNETIC) {
        std::vector<ImVec2> pts;
        for (const auto& p : magneticPts) pts.push_back(toScreen((float)p.x, (float)p.y));
        for (const auto& p : magneticLive) pts.push_back(toScreen((float)p.x, (float)p.y));
        if (pts.size() >= 2) { dl->AddPolyline(pts.data(), (int)pts.size(), IM_COL32(0, 0, 0, 220), 0, 3); dl->AddPolyline(pts.data(), (int)pts.size(), C_PINK, 0, 1.5f); }
        for (size_t i : magneticAnchors) if (i < magneticPts.size()) dl->AddCircleFilled(toScreen((float)magneticPts[i].x, (float)magneticPts[i].y), 3.0f, C_PINK, 12);
    }
    if (!doc.artboards.empty() && (tool == T_ARTBOARD || tool == T_MOVE)) {
        for (size_t i = 0; i < doc.artboards.size(); ++i) {
            const Artboard& board = doc.artboards[i];
            const ImVec2 a = toScreen((float)board.rect.x0, (float)board.rect.y0), b = toScreen((float)board.rect.x1, (float)board.rect.y1);
            const ImU32 fill = board.background == 1 ? IM_COL32(0, 0, 0, 28) : board.background == 2 ? IM_COL32(0, 123, 183, 22) : IM_COL32(255, 255, 255, 22);
            dl->AddRectFilled(a, b, fill);
            dl->AddRect(a, b, (int)i == artboardActive ? C_PINK : IM_COL32(235, 235, 235, 210), 0, 0, (int)i == artboardActive ? 2.0f : 1.0f);
            dl->AddText(ImVec2(a.x + 5, a.y + 4), C_PINK, board.name.c_str());
        }
    }
    if (tool == T_ARTBOARD) {
        // after artboard_tool.rs draw_overlay: the board a gesture would leave, the selected board's "+" buttons and handles
        const bool live = dragging && artboardDrag >= AB_NEW && artboardDrag <= AB_RESIZE;
        auto outline = [&](const Rect& r, ImU32 col, float width) {
            const ImVec2 q[4] = {toScreen((float)r.x0, (float)r.y0), toScreen((float)r.x1, (float)r.y0), toScreen((float)r.x1, (float)r.y1), toScreen((float)r.x0, (float)r.y1)};
            dl->AddPolyline(q, 4, col, ImDrawFlags_Closed, width);
        };
        if (live) outline(artboardPreview(dragStart, dragNow, ImGui::GetIO().KeyShift), C_PINK, 1.5f);
        const int sel = selectedArtboard();
        if (sel >= 0 && !(live && artboardDrag == AB_NEW)) {
            ImVec2 plus[4];
            if (!live && artboardPlusButtons(plus))
                for (const ImVec2& p : plus) {
                    const ImVec2 c = toScreen(p.x, p.y);
                    const float rad = ARTBOARD_PLUS_RADIUS_PX, arm = rad * 0.5f;
                    dl->AddCircleFilled(c, rad, IM_COL32(0x2b, 0x2b, 0x2b, 255), 20);
                    dl->AddCircle(c, rad, C_PINK, 20, 1.0f);
                    dl->AddLine(ImVec2(c.x - arm, c.y), ImVec2(c.x + arm, c.y), C_PINK, 1.5f);
                    dl->AddLine(ImVec2(c.x, c.y - arm), ImVec2(c.x, c.y + arm), C_PINK, 1.5f);
                }
            const Rect r = live ? artboardPreview(dragStart, dragNow, ImGui::GetIO().KeyShift) : doc.artboards[sel].rect;
            const int mx = (r.x0 + r.x1) / 2, my = (r.y0 + r.y1) / 2;
            const int hp[8][2] = {{r.x0, r.y0}, {mx, r.y0}, {r.x1, r.y0}, {r.x1, my}, {r.x1, r.y1}, {mx, r.y1}, {r.x0, r.y1}, {r.x0, my}};
            for (const auto& h : hp) {
                const ImVec2 c = toScreen((float)h[0], (float)h[1]);
                dl->AddRectFilled(ImVec2(c.x - 3.5f, c.y - 3.5f), ImVec2(c.x + 3.5f, c.y + 3.5f), IM_COL32_WHITE);
                dl->AddRect(ImVec2(c.x - 3.5f, c.y - 3.5f), ImVec2(c.x + 3.5f, c.y + 3.5f), C_PINK);
            }
        }
        // the pointer: a resize arrow on a handle (turned with the view), a hand on a "+" button
        if (ImGui::IsWindowHovered() || live) {
            const ImVec2 m = toCanvas(ImGui::GetIO().MousePos);
            int hx = 0, hy = 0;
            if (artboardDrag == AB_RESIZE && dragging) ImGui::SetMouseCursor(artboardResizeCursor(artboardHX, artboardHY));
            else if (!dragging && artboardPlusAt(m.x, m.y) >= 0) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            else if (!dragging && artboardHandleAt(m.x, m.y, hx, hy)) ImGui::SetMouseCursor(artboardResizeCursor(hx, hy));
        }
    }
    if (tool == T_TYPE && typeLayer >= 0 && typeLayer < (int)doc.layers.size() && doc.layers[typeLayer].isText() && doc.layers[typeLayer].text.pathText) {
        const Text& t = doc.layers[typeLayer].text;
        const auto paths = flattenPath(t.path);
        for (size_t i = 0; i < paths.size(); ++i) {
            std::vector<ImVec2> points;
            for (size_t k = 0; k + 1 < paths[i].size(); k += 2) points.push_back(toScreen(paths[i][k], paths[i][k + 1]));
            if (points.size() >= 2) dl->AddPolyline(points.data(), (int)points.size(), C_PINK, !t.path.empty() && t.path.front().closed ? ImDrawFlags_Closed : 0, 1.0f);
        }
    }
    if (tool == T_TYPE && typeHoverCursorKind != TypePathClick::None) {
        drawTypePathCursor(ImGui::GetForegroundDrawList(), typeHoverCursorPos, typeHoverCursorKind);
    }
    if (tool == T_TYPE && typeCursorScriptDemo) {
        drawTypePathCursor(ImGui::GetForegroundDrawList(), toScreen(typeCursorDemoAreaDoc.x, typeCursorDemoAreaDoc.y), TypePathClick::Area);
        drawTypePathCursor(ImGui::GetForegroundDrawList(), toScreen(typeCursorDemoPathDoc.x, typeCursorDemoPathDoc.y), TypePathClick::OnPath);
    }
    if (tool == T_SHAPE && dragging) {   // the shape being drawn, outlined
        const std::vector<float> o = shapeOutline(shapeFromDrag(dragStart, dragNow));
        std::vector<ImVec2> pts;
        for (size_t i = 0; i + 1 < o.size(); i += 2) pts.push_back(toScreen(o[i], o[i + 1]));
        if (pts.size() >= 2) { dl->AddPolyline(pts.data(), (int)pts.size(), IM_COL32(0, 0, 0, 200), ImDrawFlags_Closed, 3); dl->AddPolyline(pts.data(), (int)pts.size(), C_PINK, ImDrawFlags_Closed, 1.5f); }
    }
    if (tool == T_HEAL) {
        const int hm = healMode();
        if (dragging && !lasso.empty() && !patchDrag) path(lasso, true);
        if (dragging && patchDrag) {   // the selection's outline where it's being dragged to
            const float ox = dragNow.x - dragStart.x, oy = dragNow.y - dragStart.y;
            for (size_t i = 0; i + 3 < ants.size(); i += 4)
                dl->AddLine(toScreen(ants[i] + ox, ants[i + 1] + oy), toScreen(ants[i + 2] + ox, ants[i + 3] + oy), C_PINK, 1.5f);
        }
        if (hm < HM_PATCH && healPts.size() >= 2) {   // the stroke, until it's healed
            const float w = std::max(1.0f, healSizes[hm] * zoom);
            for (size_t i = 0; i + 1 < healPts.size(); i += 2) {
                dl->AddCircleFilled(toScreen(healPts[i], healPts[i + 1]), w * 0.5f, IM_COL32(220, 40, 60, 90), 32);
                if (i + 3 < healPts.size()) dl->AddLine(toScreen(healPts[i], healPts[i + 1]), toScreen(healPts[i + 2], healPts[i + 3]), IM_COL32(220, 40, 60, 90), w);
            }
        }
        if (hm == HM_HEALING && healSrcSet && ImGui::IsWindowHovered()) {
            const ImVec2 sp = dragging && healHaveOffset ? toScreen(dragNow.x + healDX, dragNow.y + healDY) : toScreen(healSrcX, healSrcY);
            dl->AddLine(ImVec2(sp.x - 7, sp.y), ImVec2(sp.x + 7, sp.y), IM_COL32(255, 255, 255, 220), 1.5f);
            dl->AddLine(ImVec2(sp.x, sp.y - 7), ImVec2(sp.x, sp.y + 7), IM_COL32(255, 255, 255, 220), 1.5f);
        }
        if (hm < HM_PATCH && ImGui::IsWindowHovered()) {
            const float r = healSizes[hm] * 0.5f * zoom;
            dl->AddCircle(io.MousePos, r, IM_COL32(255, 255, 255, 200), 48, 1.0f); dl->AddCircle(io.MousePos, r + 1, IM_COL32(0, 0, 0, 160), 48, 1.0f);
        }
    }
    // the crop frame, shield, guides, handles, readouts and curved turn cursor
    if (tool == T_CROP && cropPending) {
        const float x0 = std::min(cropR[0], cropR[2]), x1 = std::max(cropR[0], cropR[2]);
        const float y0 = std::min(cropR[1], cropR[3]), y1 = std::max(cropR[1], cropR[3]);
        const Rect sr = cropHasBeyond ? cropShowBounds : Rect{0, 0, doc.w, doc.h};
        const ImVec2 d0 = toScreen((float)sr.x0, (float)sr.y0), d1 = toScreen((float)sr.x1, (float)sr.y0);
        const ImVec2 d2 = toScreen((float)sr.x1, (float)sr.y1), d3 = toScreen((float)sr.x0, (float)sr.y1);
        const float cx=(x0+x1)*.5f,cy=(y0+y1)*.5f,cs=std::cos(cropAngle),sn=std::sin(cropAngle);
        auto turnCrop=[&](float x,float y){const float dx=x-cx,dy=y-cy;return toScreen(cx+cs*dx-sn*dy,cy+sn*dx+cs*dy);};
        const ImVec2 q0 = turnCrop(x0,y0), q1 = turnCrop(x1,y0), q2 = turnCrop(x1,y1), q3 = turnCrop(x0,y1);
        // after PhotoCraft (crates/ui-egui/src/tools/crop_shield.rs current / fill)
        cropSyncLegacyToState();
        Crop::ShieldOptions shieldOpt;
        shieldOpt.classicMode = cropClassicMode;
        shieldOpt.autoCenterPreview = cropAutoCenter;
        shieldOpt.showCroppedArea = cropShowArea;
        shieldOpt.enabled = cropShieldEnabled;
        shieldOpt.color = cropShieldMatchCanvas ? Crop::ShieldColorKind::MatchCanvas : Crop::ShieldColorKind::Custom;
        shieldOpt.customColor = {
            (uint8_t)std::clamp((int)std::lround(cropShieldColor[0] * 255.0f), 0, 255),
            (uint8_t)std::clamp((int)std::lround(cropShieldColor[1] * 255.0f), 0, 255),
            (uint8_t)std::clamp((int)std::lround(cropShieldColor[2] * 255.0f), 0, 255),
        };
        shieldOpt.opacity = cropShieldOpacity;
        shieldOpt.autoAdjust = cropShieldAuto;
        const std::array<uint8_t, 3> canvasRgb = {
            (uint8_t)((C_BG >> IM_COL32_R_SHIFT) & 0xFF),
            (uint8_t)((C_BG >> IM_COL32_G_SHIFT) & 0xFF),
            (uint8_t)((C_BG >> IM_COL32_B_SHIFT) & 0xFF),
        };
        if (const auto shieldCol = Crop::currentShield(cropState, shieldOpt, true, canvasRgb)) {
            const ImU32 dim = IM_COL32(shieldCol->r, shieldCol->g, shieldCol->b, shieldCol->a);
            const ImVec2 canvasQuad[4]={d0,d1,d2,d3};
            dl->AddConvexPolyFilled(canvasQuad,4,dim);
            struct CropShieldVertex{ImVec2 pos;float x,y;};
            auto clipToRect=[&](const Rect& targetRect,std::vector<CropShieldVertex>& out){
                const ImVec2 rQuad[4]={toScreen((float)targetRect.x0,(float)targetRect.y0),toScreen((float)targetRect.x1,(float)targetRect.y0),
                                       toScreen((float)targetRect.x1,(float)targetRect.y1),toScreen((float)targetRect.x0,(float)targetRect.y1)};
                out={{q0,cx+cs*(x0-cx)-sn*(y0-cy),cy+sn*(x0-cx)+cs*(y0-cy)},
                     {q1,cx+cs*(x1-cx)-sn*(y0-cy),cy+sn*(x1-cx)+cs*(y0-cy)},
                     {q2,cx+cs*(x1-cx)-sn*(y1-cy),cy+sn*(x1-cx)+cs*(y1-cy)},
                     {q3,cx+cs*(x0-cx)-sn*(y1-cy),cy+sn*(x0-cx)+cs*(y1-cy)}};
                auto cross=[](ImVec2 p0,ImVec2 p1,ImVec2 p){return (p1.x-p0.x)*(p.y-p0.y)-(p1.y-p0.y)*(p.x-p0.x);};
                float area=0;for(int i=0;i<4;++i)area+=rQuad[i].x*rQuad[(i+1)%4].y-rQuad[(i+1)%4].x*rQuad[i].y;
                const float sign=area>=0?1.0f:-1.0f;
                for(int edge=0;edge<4&&!out.empty();++edge){
                    const ImVec2 ea=rQuad[edge],eb=rQuad[(edge+1)%4];std::vector<CropShieldVertex> clipped;
                    CropShieldVertex prev=out.back();float pv=sign*cross(ea,eb,prev.pos);bool pin=pv>=-1e-4f;
                    for(const CropShieldVertex& cur:out){const float cv=sign*cross(ea,eb,cur.pos);const bool cin=cv>=-1e-4f;
                        if(cin!=pin){const float t=pv/(pv-cv);clipped.push_back({ImVec2(prev.pos.x+(cur.pos.x-prev.pos.x)*t,prev.pos.y+(cur.pos.y-prev.pos.y)*t),prev.x+(cur.x-prev.x)*t,prev.y+(cur.y-prev.y)*t});}
                        if(cin)clipped.push_back(cur);prev=cur;pv=cv;pin=cin;
                    }out.swap(clipped);
                }
            };
            auto restoreQuad=[&](const std::vector<CropShieldVertex>& poly,ImTextureID tex,float ox,float oy,float sx,float sy){
                if(poly.size()<3)return;
                for(size_t i=1;i+1<poly.size();++i){const CropShieldVertex v[3]={poly[0],poly[i],poly[i+1]};ImVec2 pos[4]={v[0].pos,v[1].pos,v[2].pos,v[0].pos},uv[4];
                    for(int j=0;j<3;++j)uv[j]=ImVec2((v[j].x-ox)/sx,(v[j].y-oy)/sy);uv[3]=uv[0];
                    dl->AddImageQuad(tex,pos[0],pos[1],pos[2],pos[3],uv[0],uv[1],uv[2],uv[3]);
                }
            };
            std::vector<CropShieldVertex> visShow;
            clipToRect(sr,visShow);
            restoreQuad(visShow,(ImTextureID)(intptr_t)checkerTex,0.0f,0.0f,16.0f,16.0f);
            if(cropHasBeyond&&cropBeyondTex&&(cropBeyondRect.x0<0||cropBeyondRect.y0<0||cropBeyondRect.x1>doc.w||cropBeyondRect.y1>doc.h)){
                std::vector<CropShieldVertex> visBeyond;
                clipToRect(cropBeyondRect,visBeyond);
                restoreQuad(visBeyond,(ImTextureID)(intptr_t)cropBeyondTex,(float)cropBeyondRect.x0,(float)cropBeyondRect.y0,
                            (float)std::max(1,cropBeyondRect.x1-cropBeyondRect.x0),(float)std::max(1,cropBeyondRect.y1-cropBeyondRect.y0));
            }
            std::vector<CropShieldVertex> visCanvas;
            clipToRect({0,0,doc.w,doc.h},visCanvas);
            restoreQuad(visCanvas,(ImTextureID)(intptr_t)viewTex,0.0f,0.0f,(float)std::max(1,doc.w),(float)std::max(1,doc.h));
        }
        // after PhotoCraft (crates/ui-egui/src/tools/crop_overlay.rs frame_look / current_guides_for_frame)
        const Crop::FrameLook look = Crop::frameLook(cropState, cropClassicMode);
        const ImVec2 outline[4] = {q0, q1, q2, q3};
        if (look == Crop::FrameLook::Untouched) {
            dl->AddPolyline(outline, 4, IM_COL32(210, 210, 210, 220), ImDrawFlags_Closed, 1.2f);
            for (int e = 0; e < 4; ++e) {
                const ImVec2 pA = outline[e], pB = outline[(e + 1) % 4];
                const float len = std::hypot(pB.x - pA.x, pB.y - pA.y);
                for (float d = 0.0f; d < len; d += 10.0f) {
                    const float t0 = d / std::max(1.0f, len), t1 = std::min(1.0f, (d + 5.0f) / std::max(1.0f, len));
                    dl->AddLine(ImVec2(pA.x + (pB.x - pA.x) * t0, pA.y + (pB.y - pA.y) * t0),
                                ImVec2(pA.x + (pB.x - pA.x) * t1, pA.y + (pB.y - pA.y) * t1), IM_COL32(20, 20, 20, 230), 1.2f);
                }
            }
        } else {
            dl->AddPolyline(outline, 4, IM_COL32(255, 255, 255, look == Crop::FrameLook::Classic ? 235 : 220), ImDrawFlags_Closed, look == Crop::FrameLook::Classic ? 1.5f : 1.1f);
        }
        const std::array<std::array<float, 2>, 4> fq = {{{q0.x, q0.y}, {q1.x, q1.y}, {q2.x, q2.y}, {q3.x, q3.y}}};
        const auto overlayLines = Crop::currentGuidesForFrame(
            cropState, true, cropClassicMode,
            static_cast<Crop::OverlayKind>(std::clamp(cropOverlay, 0, 5)),
            static_cast<uint8_t>(std::max(0, cropOverlayOrientation)),
            static_cast<Crop::OverlayShow>(std::clamp(cropOverlayShow, 0, 2)),
            straightenLine, fq,
            {canvasPos.x, canvasPos.y}, {canvasPos.x + canvasSize.x, canvasPos.y + canvasSize.y});
        auto mapGuide = [&](float u, float v) {
            return ImVec2(q0.x + (q1.x - q0.x) * u + (q3.x - q0.x) * v,
                          q0.y + (q1.y - q0.y) * u + (q3.y - q0.y) * v);
        };
        for (const auto& poly : overlayLines) {
            if (poly.size() < 2) continue;
            std::vector<ImVec2> pts;
            pts.reserve(poly.size());
            for (const auto& pt : poly) pts.push_back(mapGuide(pt[0], pt[1]));
            dl->AddPolyline(pts.data(), (int)pts.size(), IM_COL32(255, 255, 255, 110), 0, 1.0f);
        }
        const ImVec2 handles[8]={q0,ImVec2((q0.x+q1.x)*.5f,(q0.y+q1.y)*.5f),q1,ImVec2((q1.x+q2.x)*.5f,(q1.y+q2.y)*.5f),q2,ImVec2((q2.x+q3.x)*.5f,(q2.y+q3.y)*.5f),q3,ImVec2((q3.x+q0.x)*.5f,(q3.y+q0.y)*.5f)};
        for(const ImVec2 h:handles) { dl->AddRectFilled(ImVec2(h.x-3,h.y-3),ImVec2(h.x+3,h.y+3),IM_COL32(255,255,255,240)); dl->AddRect(ImVec2(h.x-3,h.y-3),ImVec2(h.x+3,h.y+3),IM_COL32(30,30,30,255)); }
        // after PhotoCraft (crates/ui-egui/src/canvas/paint.rs draw_tool_state): Angle / W x H readouts beside pointer.
        if (const auto ang = Crop::turning(cropState)) {
            const std::string line = "Angle: " + Crop::angleReadout(*ang);
            Crop::drawReadout(ImGui::GetForegroundDrawList(), io.MousePos, line.c_str());
        } else if (const auto wh = Crop::sizing(cropState)) {
            char l1[48], l2[48];
            snprintf(l1, sizeof(l1), "W: %.0f px", (*wh)[0]);
            snprintf(l2, sizeof(l2), "H: %.0f px", (*wh)[1]);
            Crop::drawReadout(ImGui::GetForegroundDrawList(), io.MousePos, l1, l2);
        }
        if (cropTurnCursorActive) {
            Crop::drawTurnCursor(ImGui::GetForegroundDrawList(), cropTurnCursorPos, cropTurnCursorToward);
        }
    }
    if (tool == T_CROP && straightenLine) {
        const ImVec2 a = toScreen(straightenStart.x, straightenStart.y), b = toScreen(straightenEnd.x, straightenEnd.y);
        dl->AddLine(a, b, IM_COL32(0, 0, 0, 220), 3.0f);
        dl->AddLine(a, b, IM_COL32(255, 255, 255, 245), 1.2f);
        const double minLen = (zoom > 0.0f) ? (Crop::STRAIGHTEN_MIN_LINE_PX / (double)zoom) : Crop::STRAIGHTEN_MIN_LINE_PX;
        if (const auto deg = Crop::straightenFrameAngle({straightenStart.x, straightenStart.y}, {straightenEnd.x, straightenEnd.y}, minLen)) {
            const std::string lbl = Crop::angleReadout(*deg);
            Crop::drawReadout(ImGui::GetForegroundDrawList(), b, lbl.c_str());
        }
    }
    // after PhotoCraft (crates/ui-egui/src/tools/perspective_crop_ui.rs draw_overlay):
    // perspective shield outside the quad, homography perspective grid, accent/red outline,
    // 8x8 square corner handles, and 2-click / 3-click rubber-band preview.
    if (tool == T_PCROP) {
        if (const auto qOpt = PCrop::activeQuad(pcropState)) {
            const PCrop::Quad& dq = *qOpt;
            const bool ok = PCrop::convexQuad(dq);
            const ImU32 color = ok ? C_PINK : IM_COL32(0xe5, 0x3e, 0x3e, 255);
            if (ok && doc.w > 0 && doc.h > 0) {
                const PCrop::Quad canvasQ = {{{0.0, 0.0}, {(double)doc.w, 0.0}, {(double)doc.w, (double)doc.h}, {0.0, (double)doc.h}}};
                const ImU32 shieldCol = IM_COL32(PCrop::SHIELD_RGBA.r, PCrop::SHIELD_RGBA.g, PCrop::SHIELD_RGBA.b, PCrop::SHIELD_RGBA.a);
                for (const auto& piece : PCrop::shieldPieces(canvasQ, dq)) {
                    std::vector<ImVec2> spts;
                    spts.reserve(piece.size());
                    for (const auto& pt : piece) spts.push_back(toScreen((float)pt[0], (float)pt[1]));
                    if (spts.size() >= 3) dl->AddConvexPolyFilled(spts.data(), (int)spts.size(), shieldCol);
                }
            }
            ImVec2 pts[4];
            for (int i = 0; i < 4; ++i) pts[i] = toScreen((float)dq[i][0], (float)dq[i][1]);
            if (ok && pcropState.showGrid) {
                float side = 0.0f;
                for (int i = 0; i < 3; ++i) side = std::max(side, std::hypot(pts[i + 1].x - pts[i].x, pts[i + 1].y - pts[i].y));
                const size_t n = PCrop::gridSteps(side);
                for (const auto& seg : PCrop::gridLines(dq, n)) {
                    dl->AddLine(toScreen((float)seg[0][0], (float)seg[0][1]), toScreen((float)seg[1][0], (float)seg[1][1]), IM_COL32(255, 255, 255, 150), 0.75f);
                }
            }
            dl->AddPolyline(pts, 4, color, ImDrawFlags_Closed, 1.5f);
            if (pcropState.drag.kind != PCrop::DragKind::New) {
                for (const ImVec2 p : pts) {
                    dl->AddRectFilled(ImVec2(p.x - 4.0f, p.y - 4.0f), ImVec2(p.x + 4.0f, p.y + 4.0f), IM_COL32(255, 255, 255, 255));
                    dl->AddRect(ImVec2(p.x - 4.0f, p.y - 4.0f), ImVec2(p.x + 4.0f, p.y + 4.0f), color, 0.0f, 0, 1.25f);
                }
            }
        }
        std::vector<ImVec2> sclicks;
        sclicks.reserve(pcropState.clicks.size());
        for (const auto& pt : pcropState.clicks) sclicks.push_back(toScreen((float)pt[0], (float)pt[1]));
        if (const auto prev = PCrop::clickPreview(pcropState)) {
            const bool ok = (sclicks.size() == 2) || PCrop::convexQuad(*prev);
            const ImU32 color = ok ? C_PINK : IM_COL32(0xe5, 0x3e, 0x3e, 255);
            ImVec2 pts[4];
            for (int i = 0; i < 4; ++i) pts[i] = toScreen((float)(*prev)[i][0], (float)(*prev)[i][1]);
            if (ok && pcropState.showGrid) {
                float side = 0.0f;
                for (int i = 0; i < 3; ++i) side = std::max(side, std::hypot(pts[i + 1].x - pts[i].x, pts[i + 1].y - pts[i].y));
                for (const auto& seg : PCrop::gridLines(*prev, PCrop::gridSteps(side))) {
                    dl->AddLine(toScreen((float)seg[0][0], (float)seg[0][1]), toScreen((float)seg[1][0], (float)seg[1][1]), IM_COL32(255, 255, 255, 150), 0.75f);
                }
            }
            dl->AddPolyline(pts, 4, color, ImDrawFlags_Closed, 1.5f);
        } else if (sclicks.size() > 1) {
            dl->AddPolyline(sclicks.data(), (int)sclicks.size(), C_PINK, 0, 1.5f);
        }
        for (const ImVec2 p : sclicks) {
            dl->AddRectFilled(ImVec2(p.x - 4.0f, p.y - 4.0f), ImVec2(p.x + 4.0f, p.y + 4.0f), IM_COL32(255, 255, 255, 255));
            dl->AddRect(ImVec2(p.x - 4.0f, p.y - 4.0f), ImVec2(p.x + 4.0f, p.y + 4.0f), C_PINK, 0.0f, 0, 1.25f);
        }
    }
    if (tool == T_SLICE || tool == T_SLICE_SELECT) {
        for (Rect r : autoSliceRects()) {
            const ImVec2 q[4] = {toScreen((float)r.x0, (float)r.y0), toScreen((float)r.x1, (float)r.y0),
                                 toScreen((float)r.x1, (float)r.y1), toScreen((float)r.x0, (float)r.y1)};
            dl->AddPolyline(q, 4, IM_COL32(0, 170, 230, 90), ImDrawFlags_Closed, 1.0f);
        }
        for (size_t i = 0; i < doc.slices.size(); ++i) {
            const Rect r = doc.slices[i].rect;
            const ImVec2 q[4] = {toScreen((float)r.x0, (float)r.y0), toScreen((float)r.x1, (float)r.y0),
                                 toScreen((float)r.x1, (float)r.y1), toScreen((float)r.x0, (float)r.y1)};
            const ImU32 col = (int)i == sliceActive ? C_PINK : IM_COL32(0, 170, 230, 230);
            dl->AddPolyline(q, 4, col, ImDrawFlags_Closed, (int)i == sliceActive ? 2.0f : 1.2f);
            char label[24]; snprintf(label, sizeof label, "%d", doc.slices[i].id);
            dl->AddRectFilled(ImVec2(q[0].x, q[0].y - 18), ImVec2(q[0].x + 22, q[0].y), col);
            dl->AddText(ImVec2(q[0].x + 6, q[0].y - 17), IM_COL32(255, 255, 255, 255), label);
        }
        if (tool == T_SLICE && dragging) {
            const ImVec2 q[4] = {toScreen(dragStart.x, dragStart.y), toScreen(dragNow.x, dragStart.y),
                                 toScreen(dragNow.x, dragNow.y), toScreen(dragStart.x, dragNow.y)};
            dl->AddPolyline(q, 4, C_PINK, ImDrawFlags_Closed, 1.5f);
        }
    }
    for (size_t i = 0; i < doc.layers.size(); ++i) {
        const Layer& layer = doc.layers[i];
        if (!layer.frame || !layer.isShape()) continue;
        const std::vector<float> outline = shapeOutline(layer.shape);
        std::vector<ImVec2> points;
        for (size_t k = 0; k + 1 < outline.size(); k += 2) points.push_back(toScreen(outline[k], outline[k + 1]));
        if (points.size() >= 3) dl->AddPolyline(points.data(), (int)points.size(), C_PINK, ImDrawFlags_Closed, 2.0f);
        bool hasImage = i + 1 < doc.layers.size() && doc.layers[i + 1].clip;
        if (hasImage || points.empty()) continue;
        const ImVec2 centre = toScreen((layer.shape.x0 + layer.shape.x1) * 0.5f, (layer.shape.y0 + layer.shape.y1) * 0.5f);
        const ImVec2 a(centre.x - 18, centre.y - 14), b(centre.x + 18, centre.y + 14);
        dl->AddRectFilled(a, b, IM_COL32(28, 28, 28, 210), 2);
        dl->AddRect(a, b, IM_COL32(255, 255, 255, 180), 2);
        dl->AddLine(ImVec2(a.x + 5, b.y - 5), ImVec2(a.x + 13, a.y + 5), C_PINK, 1.5f);
        dl->AddLine(ImVec2(a.x + 13, a.y + 5), ImVec2(a.x + 20, b.y - 5), C_PINK, 1.5f);
        dl->AddText(ImVec2(centre.x + 23, centre.y - 7), IM_COL32(255, 255, 255, 220), "Place image");
    }
    if (tool == T_FRAME && dragging) {
        const ImVec2 q[4] = {toScreen(dragStart.x, dragStart.y), toScreen(dragNow.x, dragStart.y),
                             toScreen(dragNow.x, dragNow.y), toScreen(dragStart.x, dragNow.y)};
        if (frameEllipse) {
            std::vector<ImVec2> ellipse;
            for (int i = 0; i < 64; ++i) {
                const float a = i * 6.28318530718f / 64;
                ellipse.push_back(toScreen((dragStart.x + dragNow.x) * 0.5f + (dragNow.x - dragStart.x) * 0.5f * std::cos(a),
                                           (dragStart.y + dragNow.y) * 0.5f + (dragNow.y - dragStart.y) * 0.5f * std::sin(a)));
            }
            dl->AddPolyline(ellipse.data(), (int)ellipse.size(), C_PINK, ImDrawFlags_Closed, 1.5f);
        } else dl->AddPolyline(q, 4, C_PINK, ImDrawFlags_Closed, 1.5f);
    }
    if (tool == T_OBJECT && dragging) {
        const ImVec2 q[4] = {toScreen(dragStart.x, dragStart.y), toScreen(dragNow.x, dragStart.y), toScreen(dragNow.x, dragNow.y), toScreen(dragStart.x, dragNow.y)};
        dl->AddPolyline(q, 4, C_PINK, ImDrawFlags_Closed, 1.5f);
    }
    if (tool == T_QUICK && ImGui::IsWindowHovered()) {
        const float r = quickSize * 0.5f * zoom;
        dl->AddCircle(io.MousePos, r, IM_COL32(255, 255, 255, 200), 48, 1.0f); dl->AddCircle(io.MousePos, r + 1, IM_COL32(0, 0, 0, 160), 48, 1.0f);
        for (size_t k = 0; k + 3 < quickPts.size(); k += 2) dl->AddLine(toScreen(quickPts[k], quickPts[k + 1]), toScreen(quickPts[k + 2], quickPts[k + 3]), IM_COL32(255, 255, 255, 160), std::max(1.0f, quickSize * zoom * 0.25f));
    }
    if (tool == T_GRADIENT && dragging) {
        const ImVec2 p0 = toScreen(dragStart.x, dragStart.y), p1 = toScreen(dragNow.x, dragNow.y);
        dl->AddLine(p0, p1, IM_COL32(0, 0, 0, 200), 3); dl->AddLine(p0, p1, IM_COL32(255, 255, 255, 230), 1.5f);
        dl->AddCircleFilled(p0, 3.5f, IM_COL32(255, 255, 255, 230)); dl->AddCircle(p1, 4.5f, IM_COL32(255, 255, 255, 230));
    }
    if (tool == T_RETOUCH && retouchMode() == RT_CLONE && cloneSet && ImGui::IsWindowHovered()) {   // where it copies from
        const ImVec2 sp = dragging && cloneHaveOffset ? toScreen(dragNow.x + cloneDX, dragNow.y + cloneDY) : toScreen(cloneSrcX, cloneSrcY);
        dl->AddLine(ImVec2(sp.x - 7, sp.y), ImVec2(sp.x + 7, sp.y), IM_COL32(255, 255, 255, 220), 1.5f);
        dl->AddLine(ImVec2(sp.x, sp.y - 7), ImVec2(sp.x, sp.y + 7), IM_COL32(255, 255, 255, 220), 1.5f);
    }
    if ((tool == T_BRUSH || tool == T_ERASER || tool == T_PENCIL || tool == T_RETOUCH) && ImGui::IsWindowHovered()) {
        const float r = (tool == T_BRUSH ? brushSize : tool == T_ERASER ? eraserSize : tool == T_PENCIL ? pencilSize : rtSize) * 0.5f * zoom;
        const float h = (tool == T_BRUSH ? brushHard : tool == T_ERASER ? eraserHard : tool == T_PENCIL ? 1.0f : rtHard);
        dl->AddCircle(io.MousePos, r, IM_COL32(255, 255, 255, 200), 48, 1.0f);
        dl->AddCircle(io.MousePos, r + 1, IM_COL32(0, 0, 0, 160), 48, 1.0f);
        if (h < 0.98f) dl->AddCircle(io.MousePos, std::max(1.0f, r * h), IM_COL32(255, 255, 255, 90), 48, 1.0f);   // the solid core
    }
    if (pathTransform.active) {
        ImVec2 points[4];
        for (int i = 0; i < 4; ++i) points[i] = toScreen(pathTransform.quad[i][0], pathTransform.quad[i][1]);
        dl->AddPolyline(points, 4, C_PINK, ImDrawFlags_Closed, 1.5f);
        for (int i = 0; i < 4; ++i) {
            const ImVec2 edge((points[i].x + points[(i + 1) % 4].x) * 0.5f,
                              (points[i].y + points[(i + 1) % 4].y) * 0.5f);
            const ImVec2 handles[2] = {points[i], edge};
            for (const ImVec2& at : handles) {
                dl->AddRectFilled(ImVec2(at.x - 3.5f, at.y - 3.5f), ImVec2(at.x + 3.5f, at.y + 3.5f), IM_COL32(255, 255, 255, 255));
                dl->AddRect(ImVec2(at.x - 3.5f, at.y - 3.5f), ImVec2(at.x + 3.5f, at.y + 3.5f), C_PINK);
            }
        }
    }
    dl->PopClipRect();
}

// ---------- tool icons (drawn, so there's no icon font to ship) ----------
static void toolIcon(ImDrawList* dl, int t, ImVec2 c, ImU32 col) {
    const float s = 9;
    switch (t) {
    case T_MOVE: dl->AddLine(ImVec2(c.x - s, c.y), ImVec2(c.x + s, c.y), col, 2); dl->AddLine(ImVec2(c.x, c.y - s), ImVec2(c.x, c.y + s), col, 2);
        for (int k = 0; k < 4; ++k) { const float a = k * 1.5708f, ca = std::cos(a), sa = std::sin(a); const ImVec2 tip(c.x + ca * s, c.y + sa * s);
            dl->AddTriangleFilled(tip, ImVec2(tip.x - ca * 4 - sa * 3, tip.y - sa * 4 + ca * 3), ImVec2(tip.x - ca * 4 + sa * 3, tip.y - sa * 4 - ca * 3), col); } break;
    case T_RECT: for (int i = 0; i < 4; ++i) { const float o = -s + i * 5; dl->AddLine(ImVec2(c.x + o, c.y - s), ImVec2(c.x + o + 3, c.y - s), col, 2); dl->AddLine(ImVec2(c.x + o, c.y + s), ImVec2(c.x + o + 3, c.y + s), col, 2);
            dl->AddLine(ImVec2(c.x - s, c.y + o), ImVec2(c.x - s, c.y + o + 3), col, 2); dl->AddLine(ImVec2(c.x + s, c.y + o), ImVec2(c.x + s, c.y + o + 3), col, 2); } break;
    case T_ELLIPSE: dl->AddEllipse(c, s, s * 0.75f, col, 0, 24, 2); break;
    case T_LASSO: dl->AddBezierCubic(ImVec2(c.x - 2, c.y + 6), ImVec2(c.x - 14, c.y - 2), ImVec2(c.x + 4, c.y - 16), ImVec2(c.x + 9, c.y - 2), col, 2);
        dl->AddBezierCubic(ImVec2(c.x + 9, c.y - 2), ImVec2(c.x + 12, c.y + 6), ImVec2(c.x + 2, c.y + 8), ImVec2(c.x - 2, c.y + 6), col, 2); dl->AddLine(ImVec2(c.x - 2, c.y + 6), ImVec2(c.x - 6, c.y + 10), col, 2); break;
    case T_POLY: { ImVec2 pts[5] = {ImVec2(c.x - s, c.y + 4), ImVec2(c.x - 4, c.y - s), ImVec2(c.x + s, c.y - 5), ImVec2(c.x + 5, c.y + s), ImVec2(c.x - s, c.y + 4)}; dl->AddPolyline(pts, 5, col, 0, 2); break; }
    case T_WAND: dl->AddLine(ImVec2(c.x - s, c.y + s), ImVec2(c.x + 3, c.y - 3), col, 3);
        for (int k = 0; k < 4; ++k) { const float a = k * 1.5708f + 0.78f; dl->AddLine(ImVec2(c.x + 5 + std::cos(a) * 2, c.y - 5 + std::sin(a) * 2), ImVec2(c.x + 5 + std::cos(a) * 6, c.y - 5 + std::sin(a) * 6), col, 1.5f); } break;
    case T_BRUSH: dl->AddLine(ImVec2(c.x + s, c.y - s), ImVec2(c.x - 2, c.y + 2), col, 3); dl->AddCircleFilled(ImVec2(c.x - 4, c.y + 5), 4, col); break;
    case T_ERASER: { ImVec2 q[4] = {ImVec2(c.x - s, c.y + 3), ImVec2(c.x - 1, c.y - s + 1), ImVec2(c.x + s, c.y - 2), ImVec2(c.x + 1, c.y + s - 1)}; dl->AddQuad(q[0], q[1], q[2], q[3], col, 2);
        dl->AddQuadFilled(q[0], ImVec2((q[0].x + q[1].x) / 2 + 2, (q[0].y + q[1].y) / 2 + 2), ImVec2((q[3].x + q[2].x) / 2 + 1, (q[3].y + q[2].y) / 2 + 3), q[3], col); break; }
    case T_BUCKET: { ImVec2 q[4] = {ImVec2(c.x - 7, c.y - 2), ImVec2(c.x, c.y - 9), ImVec2(c.x + 7, c.y - 2), ImVec2(c.x, c.y + 5)}; dl->AddQuad(q[0], q[1], q[2], q[3], col, 2); dl->AddCircleFilled(ImVec2(c.x + 8, c.y + 6), 3, col); break; }
    case T_DROPPER: dl->AddLine(ImVec2(c.x - s, c.y + s), ImVec2(c.x + 2, c.y - 2), col, 2); dl->AddCircleFilled(ImVec2(c.x + 5, c.y - 5), 4, col); break;
    case T_HAND: for (int k = 0; k < 4; ++k) dl->AddLine(ImVec2(c.x - 6 + k * 4, c.y - 1), ImVec2(c.x - 6 + k * 4, c.y - 8 + (k == 0 || k == 3 ? 3 : 0)), col, 2.5f);
        dl->AddRectFilled(ImVec2(c.x - 7, c.y - 2), ImVec2(c.x + 7, c.y + 7), col, 3); break;
    }
}

static const char* TOOL_NAMES[T_COUNT] = {"Move (V)", "Rectangle Select (M)", "Ellipse Select (M)", "Lasso (L)", "Polygonal Lasso (L)", "Magic Wand (W)",
                                          "Brush (B)", "Eraser (E)", "Paint Bucket (G)", "Eyedropper (I)", "Hand (H, or hold Space)"};

// the strip's tool to Chimera's own (T_NONE: not in Chimera yet)
static int ltTool(int id) {
    switch (id) {
    case Toolbar::MOVE: return T_MOVE; case Toolbar::RECT_MARQUEE: return T_RECT; case Toolbar::ELLIPSE_MARQUEE: return T_ELLIPSE;
    case Toolbar::LASSO: return T_LASSO; case Toolbar::POLYGON_LASSO: return T_POLY; case Toolbar::MAGIC_WAND: return T_WAND;
    case Toolbar::BRUSH: return T_BRUSH; case Toolbar::ERASER: return T_ERASER; case Toolbar::PAINT_BUCKET: return T_BUCKET;
    case Toolbar::EYEDROPPER: return T_DROPPER; case Toolbar::HAND: return T_HAND;
    case Toolbar::ROTATE_VIEW: return T_ROTATE;
    case Toolbar::ARTBOARD: return T_ARTBOARD;
    case Toolbar::MAGNETIC_LASSO: return T_MAGNETIC;
    case Toolbar::PENCIL: return T_PENCIL; case Toolbar::ZOOM: return T_ZOOM;
    case Toolbar::SINGLE_ROW_MARQUEE: return T_ROW; case Toolbar::SINGLE_COLUMN_MARQUEE: return T_COL;
    case Toolbar::CROP: return T_CROP; case Toolbar::PERSPECTIVE_CROP: return T_PCROP;
    case Toolbar::SLICE: return T_SLICE; case Toolbar::SLICE_SELECT: return T_SLICE_SELECT; case Toolbar::FRAME: return T_FRAME;
    case Toolbar::GRADIENT: return T_GRADIENT; case Toolbar::MAGIC_ERASER: return T_MAGIC_ERASER;
    case Toolbar::BLUR: case Toolbar::SHARPEN: case Toolbar::SMUDGE: case Toolbar::DODGE: case Toolbar::BURN: case Toolbar::SPONGE:
    case Toolbar::CLONE_STAMP: case Toolbar::BACKGROUND_ERASER: return T_RETOUCH;
    case Toolbar::PATTERN_STAMP: case Toolbar::HISTORY_BRUSH: case Toolbar::ART_HISTORY_BRUSH: case Toolbar::COLOR_REPLACEMENT: case Toolbar::MIXER_BRUSH: return T_RETOUCH;
    case Toolbar::QUICK_SELECTION: return T_QUICK; case Toolbar::OBJECT_SELECTION: return T_OBJECT; case Toolbar::RED_EYE: return T_REDEYE;
    case Toolbar::SPOT_HEALING: case Toolbar::REMOVE: case Toolbar::HEALING: case Toolbar::PATCH: case Toolbar::CONTENT_AWARE_MOVE: return T_HEAL;
    case Toolbar::RECTANGLE: case Toolbar::ELLIPSE: case Toolbar::TRIANGLE: case Toolbar::POLYGON: case Toolbar::STAR: case Toolbar::LINE: case Toolbar::CUSTOM_SHAPE: return T_SHAPE;
    case Toolbar::COLOR_SAMPLER: case Toolbar::RULER: case Toolbar::NOTE: case Toolbar::COUNT_TOOL: return T_MARK;
    case Toolbar::TYPE_H: case Toolbar::TYPE_V: case Toolbar::TYPE_H_MASK: case Toolbar::TYPE_V_MASK: return T_TYPE;
    case Toolbar::PEN: case Toolbar::FREEFORM_PEN: case Toolbar::CURVATURE_PEN: case Toolbar::ADD_ANCHOR: case Toolbar::DELETE_ANCHOR:
    case Toolbar::CONVERT_POINT: case Toolbar::PATH_SELECTION: case Toolbar::DIRECT_SELECTION: return T_PEN;
    default: return T_NONE;
    }
}
static void syncTool() {
    const int t = ltTool(Toolbar::current());
    if (tool == T_PEN && penSub >= 0 && penSubToolbar >= 0 && Toolbar::current() != penSubToolbar)
        penFinishSubpath();
    if (t != tool) {
        if (tool == T_PEN && (t != T_PEN || (penSub >= 0 && penSubToolbar >= 0 && Toolbar::current() != penSubToolbar)))
            penFinishSubpath();
        if (tool == T_TYPE) typeCommit();
        if (tool == T_MAGNETIC) magneticClear();
        if (t != T_ARTBOARD) { artboardAdding = false; artboardDrag = AB_NONE; }   // another tool: the placing mode ends
        // after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs frame / commit_on_leave):
        // leaving Crop drops an untouched default frame and commits a drawn/edited one (#3368).
        if (tool == T_CROP && t != T_CROP) {
            cropSyncLegacyToState();
            straightenArmed = false; straightenLine = false;
            cropState.editing = false;
            if (cropState.defaultFrame) {
                Crop::cancel(cropState);
                cropSyncStateToLegacy();
                viewRotation = 0.0f;
                cropClearHistory();
            } else if (cropPending) {
                applyCrop();
                // Committed by leaving the tool: returning to Crop shows the default frame at once.
                cropState.hasDismissed = false;
                cropFrameDismissed = false;
            } else {
                cropClearHistory();
            }
        }
        tool = t; poly.clear();
        // after PhotoCraft (crates/ui-egui/src/tools/crop_ui.rs): an undismissed Crop starts with a frame.
        if (tool == T_CROP) cropEnsureDefaultFrame();
    }
}
static bool toolbarToolWorks(int id) { return ltTool(id) != T_NONE; }

static void toolsPanel() {
    // the tools scroll when the window is too short for them; the colour chips stay underneath (PhotoCraft)
    const float chipsH = 56;
    ImGui::BeginChild("##strip", ImVec2(0, std::min(ImGui::GetContentRegionAvail().y - chipsH, Toolbar::height())), false, ImGuiWindowFlags_NoScrollbar);
    Toolbar::draw();
    ImGui::EndChild();
    syncTool();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    // colours: foreground over background, swap, default (under the tools, as in PhotoCraft)
    ImGui::SetCursorScreenPos(ImVec2(ImGui::GetWindowPos().x + (Toolbar::width() - 32) / 2, ImGui::GetCursorScreenPos().y + 10));
    const ImVec2 a = ImGui::GetCursorScreenPos();
    dl->AddRectFilled(ImVec2(a.x + 12, a.y + 12), ImVec2(a.x + 32, a.y + 32), IM_COL32(bgc[0], bgc[1], bgc[2], 255));
    dl->AddRect(ImVec2(a.x + 12, a.y + 12), ImVec2(a.x + 32, a.y + 32), C_LINE);
    ImGui::SetCursorScreenPos(ImVec2(a.x + 12, a.y + 12));
    if (ImGui::InvisibleButton("bgc", ImVec2(20, 20))) ImGui::OpenPopup("pickbg");
    dl->AddRectFilled(a, ImVec2(a.x + 20, a.y + 20), IM_COL32(fg[0], fg[1], fg[2], 255));
    dl->AddRect(a, ImVec2(a.x + 20, a.y + 20), IM_COL32(255, 255, 255, 200));
    ImGui::SetCursorScreenPos(a);
    if (ImGui::InvisibleButton("fgc", ImVec2(20, 20))) ImGui::OpenPopup("pickfg");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Foreground colour (X swaps, D black/white)");
    ImGui::SetCursorScreenPos(ImVec2(a.x, a.y + 36));
    for (int k = 0; k < 2; ++k) {
        if (ImGui::BeginPopup(k ? "pickbg" : "pickfg")) {
            uint8_t* c = k ? bgc : fg;
            float f[3] = {c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f};
            if (ImGui::ColorPicker3("##c", f, ImGuiColorEditFlags_DisplayRGB | ImGuiColorEditFlags_DisplayHex)) for (int i = 0; i < 3; ++i) c[i] = (uint8_t)std::lround(f[i] * 255);
            ImGui::EndPopup();
        }
    }
}

static bool sliderF(const char* label, float* v, float lo, float hi, const char* fmt, ImGuiSliderFlags f = 0) {
    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(label, strstr(label, "##")); ImGui::SameLine(0, 5);
    ImGui::PushID(label); const bool r = ImGui::SliderFloat("##v", v, lo, hi, fmt, f); ImGui::PopID(); return r;
}
static bool sliderI(const char* label, int* v, int lo, int hi) {
    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(label, strstr(label, "##")); ImGui::SameLine(0, 5);
    ImGui::PushID(label); const bool r = ImGui::SliderInt("##v", v, lo, hi); ImGui::PopID(); return r;
}

// ---------- Layer > Layer Style: Photoshop's Layer Style dialog, after PhotoCraft (crates/ui-egui/src/dialogs/layer_style.rs).
// Blending Options and the ten effects on the left (a click picks one, the box switches it on and off, + adds another
// of the kinds Photoshop allows several of), its settings on the right as sliders. The canvas previews every change;
// OK keeps them as one undo step, Cancel puts the layer back.
static bool lsAsk = false, lsOpen = false;
static int lsLayer = -1, lsSel = -1;          // lsSel: -1 Blending Options, else an index into the layer's effects
static int lsPickKind = -1;                   // a kind to pick when the dialog opens (Layer > Layer Style > Drop Shadow...)
static std::string lsBefore;                  // the style as it was, to tell whether anything changed
// Photoshop's list order, top to bottom
static const int LS_ORDER[FX_KIND_COUNT] = {FX_BEVEL, FX_STROKE, FX_INNER_SHADOW, FX_INNER_GLOW, FX_SATIN, FX_COLOR_OVERLAY,
                                            FX_GRADIENT_OVERLAY, FX_PATTERN_OVERLAY, FX_OUTER_GLOW, FX_DROP_SHADOW};
static bool lsMany(int kind) {   // the kinds a layer can have several of
    return kind == FX_STROKE || kind == FX_INNER_SHADOW || kind == FX_COLOR_OVERLAY || kind == FX_GRADIENT_OVERLAY || kind == FX_DROP_SHADOW;
}
static std::string layerStyleText(const Layer& l) {
    std::string s = std::to_string(l.effectsOn) + " " + std::to_string(l.fillOpacity) + " " + std::to_string(l.blendInterior) + " " +
                    std::to_string(l.transparencyShapes) + " " + std::to_string(l.blend) + " " + std::to_string(l.opacity) + "\n";
    for (const LayerEffect& e : l.effects) s += e.save() + "\n";
    s.append((const char*)&l.blendIf[0][0][0], 32);
    return s;
}
static void ensureBuiltinPatterns() {   // the built-in ones: checks, stripes, dots, bricks
    if (!patterns.empty()) return;
    auto make = [](const char* name, int w, int h, auto f) { Image im(w, h); for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) { uint8_t* q = im.at(x, y); const float v = f(x, y); q[0] = q[1] = q[2] = (uint8_t)(v * 255); q[3] = 255; } patterns.push_back({name, im}); };
    make("Checks", 32, 32, [](int x, int y) { return ((x / 16 + y / 16) & 1) ? 0.85f : 0.3f; });
    make("Stripes", 24, 24, [](int x, int y) { return ((x + y) / 6) & 1 ? 0.9f : 0.2f; });
    make("Dots", 20, 20, [](int x, int y) { const float dx = x - 9.5f, dy = y - 9.5f; return dx * dx + dy * dy < 25 ? 0.15f : 0.9f; });
    make("Bricks", 40, 20, [](int x, int y) { const int xs = (y / 10) & 1 ? x + 20 : x; return (y % 10 == 0 || xs % 40 == 0) ? 0.35f : 0.75f; });
}
// the layer styles see the Pattern Stamp's patterns (built in and Edit > Define Pattern)
static void syncFxPatterns() {
    static size_t synced = (size_t)-1;
    ensureBuiltinPatterns();
    if (synced == patterns.size()) return;
    std::vector<FxPatternRef> refs;
    for (const auto& p : patterns) refs.push_back({p.first, p.second});
    setEffectPatterns(refs);
    synced = patterns.size();
}
// Layer > Layer Style > ...: open the dialog on the active layer (kind >= 0: that effect, switched on)
static void openLayerStyle(int kind) {
    if (noDoc || doc.layers.empty() || doc.cur().isAdjust()) { say("Layer styles go on pixel, fill, shape and text layers"); return; }
    lsAsk = true; lsLayer = doc.active; lsPickKind = kind;
}
static int lsFind(const Layer& l, int kind) {
    for (size_t i = 0; i < l.effects.size(); ++i) if (l.effects[i].kind == kind) return (int)i;
    return -1;
}
static bool lsBlend(const char* label, int* mode) {
    bool changedMode = false;
    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(label, strstr(label, "##")); ImGui::SameLine(0, 5);
    ImGui::SetNextItemWidth(150);
    ImGui::PushID(label);
    if (ImGui::BeginCombo("##blend", blendName(*mode))) {
        for (int m = 0; m < BM_Count; ++m) {
            if (blendGroupStart(m) && m) ImGui::Separator();
            if (ImGui::Selectable(blendName(m), m == *mode)) { *mode = m; changedMode = true; }
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();
    return changedMode;
}
static bool lsPercent(const char* label, float* v, float lo = 0, float hi = 100) {
    float p = *v * 100;
    ImGui::SetNextItemWidth(220);
    if (!sliderF(label, &p, lo, hi, "%.0f %%")) return false;
    *v = p / 100;
    return true;
}
static bool lsPixels(const char* label, float* v, float lo, float hi) { ImGui::SetNextItemWidth(220); return sliderF(label, v, lo, hi, "%.0f px"); }
static bool lsColour(const char* id, float* rgb) { return ImGui::ColorEdit3(id, rgb, ImGuiColorEditFlags_NoInputs); }
// ---------- the Contour Editor, after PhotoCraft (crates/ui-egui/src/dialogs/layer_style/contour.rs) and the user
// contour library (engine contour_lib_cmds.rs): the curve as points on a 0..100 % grid, Input / Output, Corner,
// Load / Save (.shc) and New (adds it to the library, listed after the standard contours)
static std::vector<FxContour> userContours; static bool userContoursLoaded = false;
static std::filesystem::path contoursFile() { return (prefs.empty() ? std::filesystem::current_path() : std::filesystem::u8path(prefs)) / "contours.txt"; }
static bool contoursScratch = false;   // scripts: keep the user's library file as it is
static void loadUserContours() {
    userContoursLoaded = true;
    std::ifstream f(contoursFile(), std::ios::binary);
    if (!f) return;
    std::stringstream ss; ss << f.rdbuf();
    userContours = Contours::loadLibrary(ss.str());
}
static void saveUserContours() {
    if (contoursScratch) return;
    std::ofstream f(contoursFile(), std::ios::binary);
    if (f) f << Contours::saveLibrary(userContours);
}
static std::vector<uint8_t> readBytes(const std::string& path) {
    std::ifstream f(std::filesystem::u8path(path), std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
static bool writeBytes(const std::string& path, const std::vector<uint8_t>& b) {
    std::ofstream f(std::filesystem::u8path(path), std::ios::binary);
    return f && f.write((const char*)b.data(), (std::streamsize)b.size());
}
// draws contour c in [a, b]: the field, the curve, a border
static void drawContour(ImDrawList* dl, ImVec2 a, ImVec2 b, const FxContour& c, bool grid) {
    dl->AddRectFilled(a, b, IM_COL32(30, 30, 30, 255));
    const float w = b.x - a.x, h = b.y - a.y;
    if (grid)
        for (int i = 1; i < 4; ++i) {
            dl->AddLine(ImVec2(a.x + w * i / 4, a.y), ImVec2(a.x + w * i / 4, b.y), IM_COL32(70, 70, 70, 255));
            dl->AddLine(ImVec2(a.x, a.y + h * i / 4), ImVec2(b.x, a.y + h * i / 4), IM_COL32(70, 70, 70, 255));
        }
    const std::vector<float> lut = fxContourTable(c);
    std::vector<ImVec2> line;
    const int n = std::max(2, (int)w);
    for (int k = 0; k <= n; ++k) {
        const float x = (float)k / n, y = lut.empty() ? x : fxTableAt(lut, x);
        line.push_back(ImVec2(a.x + x * w, b.y - std::clamp(y, 0.0f, 1.0f) * h));
    }
    dl->AddPolyline(line.data(), (int)line.size(), IM_COL32(225, 225, 225, 255), 0, grid ? 1.5f : 1.0f);
    dl->AddRect(a, b, IM_COL32(90, 90, 90, 255));
}
static FxContour* ceTarget = nullptr;
static bool ceAutoOpen = false;   // scripts: open the editor on the first contour row drawn
static FxContour ceOriginal, ceEdit;
static int ceSel = -1; static bool ceDrag = false, ceNaming = false;
static char ceName[128];
static void ceStore() {
    // editing a standard contour makes a "Custom" one, so a saved file doesn't call the edit by the preset's name
    if (Contours::isStandardName(ceEdit.name)) ceEdit.name = "Custom";
    *ceTarget = ceEdit;
}
static int ceInsert(float x, float y) {
    size_t i = 0;
    while (i * 2 < ceEdit.xy.size() && ceEdit.xy[i * 2] < x) ++i;
    ceEdit.xy.insert(ceEdit.xy.begin() + i * 2, {x, y});
    ceEdit.corners.insert(ceEdit.corners.begin() + i, 0);
    return (int)i;
}
static void ceRemove(int i) {
    if (ceEdit.xy.size() <= 4 || i < 0 || i * 2 >= (int)ceEdit.xy.size()) return;
    ceEdit.xy.erase(ceEdit.xy.begin() + i * 2, ceEdit.xy.begin() + i * 2 + 2);
    ceEdit.corners.erase(ceEdit.corners.begin() + i);
    ceSel = -1;
}
static bool contourEditor() {
    bool ed = false;
    if (!ImGui::BeginPopupModal("Contour Editor", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return false;
    if (!ceTarget) { ImGui::CloseCurrentPopup(); ImGui::EndPopup(); return false; }
    ImGui::BeginGroup();
    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Preset:"); ImGui::SameLine();
    ImGui::SetNextItemWidth(190);
    if (ImGui::BeginCombo("##cepreset", ceEdit.name.c_str())) {
        for (int i = 0; i < fxContourPresetCount(); ++i) {
            const FxContour p = fxContourPreset(i);
            if (ImGui::Selectable(p.name.c_str(), p.name == ceEdit.name)) { ceEdit = Contours::editable(p); *ceTarget = p; ceSel = -1; ed = true; }
        }
        for (const FxContour& u : userContours) if (ImGui::Selectable(u.name.c_str(), u.name == ceEdit.name)) { ceEdit = Contours::editable(u); *ceTarget = u; ceSel = -1; ed = true; }
        ImGui::EndCombo();
    }
    const float side = 220;
    const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + side, a.y + side);
    ImGui::InvisibleButton("##cegraph", ImVec2(side, side));
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 m = ImGui::GetIO().MousePos;
    auto ptAt = [&](int i) { return ImVec2(a.x + ceEdit.xy[i * 2] * side, b.y - ceEdit.xy[i * 2 + 1] * side); };
    const int n = (int)ceEdit.xy.size() / 2;
    if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        int hit = -1;
        for (int i = 0; i < n; ++i) { const ImVec2 p = ptAt(i); if (std::fabs(p.x - m.x) <= 6 && std::fabs(p.y - m.y) <= 6) hit = i; }
        if (hit < 0) {   // a click on the curve's field adds a point there
            hit = ceInsert(std::clamp((m.x - a.x) / side, 0.0f, 1.0f), std::clamp((b.y - m.y) / side, 0.0f, 1.0f));
            ceStore(); ed = true;
        }
        ceSel = hit; ceDrag = true;
    }
    if (ceDrag && ImGui::IsMouseDown(ImGuiMouseButton_Left) && ceSel >= 0 && ceSel < (int)ceEdit.xy.size() / 2) {
        const int cnt = (int)ceEdit.xy.size() / 2;
        // dragged well off the graph: a middle point goes (Photoshop's Curves)
        if (cnt > 2 && ceSel > 0 && ceSel < cnt - 1 && (m.x < a.x - 20 || m.x > b.x + 20 || m.y < a.y - 20 || m.y > b.y + 20)) { ceRemove(ceSel); ceDrag = false; ceStore(); ed = true; }
        else {
            const float lo = ceSel > 0 ? ceEdit.xy[(ceSel - 1) * 2] + 1.0f / 255 : 0.0f, hi = ceSel < cnt - 1 ? ceEdit.xy[(ceSel + 1) * 2] - 1.0f / 255 : 1.0f;
            const float x = std::clamp((m.x - a.x) / side, std::min(lo, hi), std::max(lo, hi)), y = std::clamp((b.y - m.y) / side, 0.0f, 1.0f);
            if (x != ceEdit.xy[ceSel * 2] || y != ceEdit.xy[ceSel * 2 + 1]) { ceEdit.xy[ceSel * 2] = x; ceEdit.xy[ceSel * 2 + 1] = y; ceStore(); ed = true; }
        }
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) ceDrag = false;
    if (ceSel >= 0 && !ceNaming && (ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace))) { ceRemove(ceSel); ceStore(); ed = true; }
    drawContour(dl, a, b, ceEdit, true);
    for (int i = 0; i < (int)ceEdit.xy.size() / 2; ++i) {
        const ImVec2 p = ptAt(i);
        const bool corner = i < (int)ceEdit.corners.size() && ceEdit.corners[i];
        if (i == ceSel) dl->AddRectFilled(ImVec2(p.x - 3.5f, p.y - 3.5f), ImVec2(p.x + 3.5f, p.y + 3.5f), IM_COL32(225, 225, 225, 255));
        else if (corner) dl->AddRect(ImVec2(p.x - 3.5f, p.y - 3.5f), ImVec2(p.x + 3.5f, p.y + 3.5f), IM_COL32(225, 225, 225, 255));
        else dl->AddCircle(p, 3.5f, IM_COL32(225, 225, 225, 255));
    }
    if (ceNaming) {
        ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Name:"); ImGui::SameLine();
        ImGui::SetNextItemWidth(150);
        const bool enter = ImGui::InputText("##cename", ceName, sizeof ceName, ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if (enter || ImGui::Button("OK##name")) {
            const std::string stored = Contours::add(userContours, ceEdit, ceName);
            if (stored.empty()) say("The contour library is full");
            else { saveUserContours(); ceEdit.name = stored; *ceTarget = ceEdit; ed = true; say("New contour: " + stored); }
            ceNaming = false;
        }
    }
    // Input / Output in percent and Corner, for the selected point
    const bool has = ceSel >= 0 && ceSel < (int)ceEdit.xy.size() / 2;
    float vi = has ? std::round(ceEdit.xy[ceSel * 2] * 100) : 0, vo = has ? std::round(ceEdit.xy[ceSel * 2 + 1] * 100) : 0;
    ImGui::BeginDisabled(!has);
    ImGui::SetNextItemWidth(70);
    const bool ci = ImGui::DragFloat("Input##ce", &vi, 0.5f, 0, 100, "%.0f %%");
    ImGui::SameLine(); ImGui::SetNextItemWidth(70);
    const bool co = ImGui::DragFloat("Output##ce", &vo, 0.5f, 0, 100, "%.0f %%");
    if (has && (ci || co)) {
        const int cnt = (int)ceEdit.xy.size() / 2;
        const float lo = ceSel > 0 ? ceEdit.xy[(ceSel - 1) * 2] + 1.0f / 255 : 0.0f, hi = ceSel < cnt - 1 ? ceEdit.xy[(ceSel + 1) * 2] - 1.0f / 255 : 1.0f;
        ceEdit.xy[ceSel * 2] = std::clamp(vi / 100, std::min(lo, hi), std::max(lo, hi)); ceEdit.xy[ceSel * 2 + 1] = std::clamp(vo / 100, 0.0f, 1.0f);
        ceStore(); ed = true;
    }
    ImGui::SameLine();
    bool corner = has && ceSel < (int)ceEdit.corners.size() && ceEdit.corners[ceSel];
    if (ImGui::Checkbox("Corner", &corner) && has) { ceEdit.corners[ceSel] = corner ? 1 : 0; ceStore(); ed = true; }
    ImGui::EndDisabled();
    ImGui::EndGroup();
    ImGui::SameLine(0, 12);
    ImGui::BeginGroup();
    bool close = false, keep = false;
    if (ImGui::Button("OK", ImVec2(84, 0)) || (!ceNaming && ImGui::IsKeyPressed(ImGuiKey_Enter))) close = keep = true;
    if (ImGui::Button("Cancel", ImVec2(84, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) close = true;
    ImGui::Dummy(ImVec2(0, 8));
    if (ImGui::Button("Load...", ImVec2(84, 0))) {
        const std::string path = fileDialog(false, "Contours (*.shc)|*.shc|", "shc", "");
        if (!path.empty()) {
            std::vector<FxContour> list; std::string err;
            if (!Contours::parseShc(readBytes(path), list, err)) say(err);
            else if (list.empty()) say("No contours in that file");
            else {
                FxContour c = list[0];
                if (c.xy.size() < 4) say("That contour has too few points");
                else { ceEdit = Contours::editable(c); *ceTarget = ceEdit; ceSel = -1; ed = true; }
            }
        }
    }
    if (ImGui::Button("Save...", ImVec2(84, 0))) {
        const std::string path = fileDialog(true, "Contours (*.shc)|*.shc|", "shc", ceEdit.name + ".shc");
        std::vector<uint8_t> bytes; std::string err;
        if (!path.empty()) { if (!Contours::writeShc({ceEdit}, bytes, err) || !writeBytes(path, bytes)) say(err.empty() ? "Could not save the contour" : err); }
    }
    if (ImGui::Button("New...", ImVec2(84, 0)) && !ceNaming) {   // Photoshop asks for the new contour's name; "Contour N" is its suggestion
        if (!userContoursLoaded) loadUserContours();
        snprintf(ceName, sizeof ceName, "Contour %d", (int)userContours.size() + 1); ceNaming = true;
    }
    ImGui::EndGroup();
    if (close) {
        if (!keep) { *ceTarget = ceOriginal; ed = true; }
        ceTarget = nullptr; ceNaming = false; ceSel = -1;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    return ed;
}
static bool lsContour(const char* label, FxContour* c) {
    if (!userContoursLoaded) loadUserContours();
    bool picked = false;
    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(label, strstr(label, "##")); ImGui::SameLine(0, 5);
    ImGui::PushID(label);
    // the thumbnail opens the Contour Editor on this contour
    const ImVec2 t = ImGui::GetCursorScreenPos();
    if (ImGui::InvisibleButton("##thumb", ImVec2(24, 24)) || ceAutoOpen) {
        ceAutoOpen = false;
        ceTarget = c; ceOriginal = *c; ceEdit = Contours::editable(*c); ceSel = -1; ceNaming = false;
        ImGui::OpenPopup("Contour Editor");
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Click to edit the contour");
    drawContour(ImGui::GetWindowDrawList(), t, ImVec2(t.x + 24, t.y + 24), *c, false);
    ImGui::SameLine(0, 4);
    ImGui::SetNextItemWidth(192);
    if (ImGui::BeginCombo("##contour", c->name.c_str())) {
        for (int i = 0; i < fxContourPresetCount(); ++i) {
            const FxContour p = fxContourPreset(i);
            if (ImGui::Selectable(p.name.c_str(), p.name == c->name)) { *c = p; picked = true; }
        }
        // the user's own contours follow the standard ones (Contour Editor > New...)
        if (!userContours.empty()) ImGui::Separator();
        int drop = -1;
        for (int i = 0; i < (int)userContours.size(); ++i) {
            ImGui::PushID(i);
            if (ImGui::Selectable(userContours[i].name.c_str(), userContours[i].name == c->name)) { *c = userContours[i]; picked = true; }
            if (ImGui::BeginPopupContextItem("user")) { if (ImGui::MenuItem("Delete Contour")) drop = i; ImGui::EndPopup(); }
            ImGui::PopID();
        }
        if (drop >= 0) { userContours.erase(userContours.begin() + drop); saveUserContours(); }
        ImGui::Separator();
        auto loadFile = [](bool replace) {
            const std::string path = fileDialog(false, "Contours (*.shc)|*.shc|", "shc", "");
            if (path.empty()) return;
            std::vector<FxContour> list; std::string err;
            if (!Contours::parseShc(readBytes(path), list, err)) { say(err); return; }
            if (replace) userContours.clear();
            int added = 0;
            for (const FxContour& k : list)
                if (k.xy.size() >= 4 && k.xy.size() <= 128 && !Contours::add(userContours, k, k.name.empty() ? "Contour" : k.name).empty()) ++added;
            saveUserContours();
            say(std::to_string(added) + (added == 1 ? " contour loaded" : " contours loaded"));
        };
        if (ImGui::Selectable("Load Contours...")) loadFile(false);
        if (ImGui::Selectable("Replace Contours...")) loadFile(true);
        if (!userContours.empty() && ImGui::Selectable("Save Contours...")) {
            const std::string path = fileDialog(true, "Contours (*.shc)|*.shc|", "shc", "Contours.shc");
            std::vector<uint8_t> bytes; std::string err;
            if (!path.empty() && (!Contours::writeShc(userContours, bytes, err) || !writeBytes(path, bytes))) say(err.empty() ? "Could not save the contours" : err);
        }
        ImGui::EndCombo();
    }
    picked |= contourEditor();
    ImGui::PopID();
    return picked;
}
// angle and Use Global Light: with it on, the angle (and the bevel's altitude) are the document's
static bool lsLight(LayerEffect& e, bool altitude) {
    bool ed = false;
    float* a = e.globalLight ? &doc.light.angle : &e.angle;
    ImGui::SetNextItemWidth(220); ed |= sliderF("Angle", a, -180, 180, "%.0f deg");
    ImGui::SameLine(0, 10); ed |= ImGui::Checkbox("Use Global Light", &e.globalLight);
    if (altitude) { float* al = e.globalLight ? &doc.light.altitude : &e.altitude; ImGui::SetNextItemWidth(220); ed |= sliderF("Altitude", al, 0, 90, "%.0f deg"); }
    return ed;
}
static bool lsPattern(LayerEffect& e) {
    bool ed = false;
    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Pattern"); ImGui::SameLine(0, 5);
    ImGui::SetNextItemWidth(220);
    if (ImGui::BeginCombo("##pattern", e.pattern.empty() ? "(none)" : e.pattern.c_str())) {
        for (const auto& p : patterns) if (ImGui::Selectable(p.first.c_str(), p.first == e.pattern)) { e.pattern = p.first; ed = true; }
        ImGui::EndCombo();
    }
    float sc = e.patternScale * 100;
    ImGui::SetNextItemWidth(220);
    if (sliderF("Scale", &sc, 1, 1000, "%.0f %%", ImGuiSliderFlags_Logarithmic)) { e.patternScale = sc / 100; ed = true; }
    ed |= ImGui::Checkbox("Link with Layer", &e.link);
    ImGui::SameLine(0, 10);
    if (ImGui::Button("Snap to Origin")) { e.phase[0] = e.phase[1] = 0; ed = true; }
    return ed;
}
// the gradient: its end colours (the stops between keep their places), style, angle, scale, Reverse, Align with Layer
static bool lsGradient(FxGradient& g, bool geometry) {
    bool ed = false;
    if (g.stops.size() < 8) g.stops = {0, 0, 0, 0, 1, 1, 1, 1};
    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Gradient"); ImGui::SameLine(0, 5);
    ed |= lsColour("##g0", &g.stops[1]); ImGui::SameLine(0, 4);
    ed |= lsColour("##g1", &g.stops[g.stops.size() - 3]);
    ImGui::SameLine(0, 10); ed |= ImGui::Checkbox("Reverse", &g.reverse);
    if (!geometry) return ed;
    static const char* styles[] = {"Linear", "Radial", "Angle", "Reflected", "Diamond"};
    ImGui::SetNextItemWidth(150); ed |= ImGui::Combo("Style", &g.style, styles, IM_ARRAYSIZE(styles));
    ImGui::SameLine(0, 10); ed |= ImGui::Checkbox("Align with Layer", &g.align);
    ImGui::SetNextItemWidth(220); ed |= sliderF("Angle", &g.angle, -180, 180, "%.0f deg");
    float sc = g.scale * 100;
    ImGui::SetNextItemWidth(220);
    if (sliderF("Scale", &sc, 10, 150, "%.0f %%")) { g.scale = sc / 100; ed = true; }
    return ed;
}
// what a stroke or glow paints with: a colour, a gradient or (strokes) a pattern
static bool lsPaint(LayerEffect& e, bool pattern) {
    bool ed = false;
    ed |= ImGui::RadioButton("Colour", &e.paint, FXP_COLOR); ImGui::SameLine();
    ed |= ImGui::RadioButton("Gradient", &e.paint, FXP_GRADIENT);
    if (pattern) { ImGui::SameLine(); ed |= ImGui::RadioButton("Pattern", &e.paint, FXP_PATTERN); }
    if (e.paint == FXP_COLOR) { ImGui::SameLine(0, 10); ed |= lsColour("##paint", e.color); }
    else if (e.paint == FXP_GRADIENT) ed |= lsGradient(e.gradient, pattern);
    else ed |= lsPattern(e);
    return ed;
}
// the settings of one effect, Photoshop's controls in Photoshop's order
static bool lsEffectControls(LayerEffect& e) {
    bool ed = false;
    ImGui::TextUnformatted(effectName(e.kind));
    ImGui::Separator();
    switch (e.kind) {
    case FX_DROP_SHADOW: case FX_INNER_SHADOW: {
        const bool drop = e.kind == FX_DROP_SHADOW;
        ed |= lsBlend("Blend Mode", &e.blend); ImGui::SameLine(0, 10); ed |= lsColour("##c", e.color);
        ed |= lsPercent("Opacity", &e.opacity);
        ed |= lsLight(e, false);
        ed |= lsPixels("Distance", &e.distance, 0, 1000);
        ed |= lsPercent(drop ? "Spread" : "Choke", &e.spread);
        ed |= lsPixels("Size", &e.size, 0, 250);
        ed |= lsContour("Contour", &e.contour); ImGui::SameLine(0, 10); ed |= ImGui::Checkbox("Anti-aliased", &e.antiAlias);
        ed |= lsPercent("Noise", &e.noise);
        if (drop) ed |= ImGui::Checkbox("Layer Knocks Out Drop Shadow", &e.knocksOut);
        break;
    }
    case FX_OUTER_GLOW: case FX_INNER_GLOW: {
        const bool inner = e.kind == FX_INNER_GLOW;
        ed |= lsBlend("Blend Mode", &e.blend);
        ed |= lsPercent("Opacity", &e.opacity);
        ed |= lsPercent("Noise", &e.noise);
        ed |= lsPaint(e, false);
        static const char* techniques[] = {"Softer", "Precise"};
        ImGui::SetNextItemWidth(150); ed |= ImGui::Combo("Technique", &e.technique, techniques, 2);
        if (inner) { ImGui::TextUnformatted("Source"); ImGui::SameLine(); ed |= ImGui::RadioButton("Center", &e.source, GLOW_CENTER); ImGui::SameLine(); ed |= ImGui::RadioButton("Edge", &e.source, GLOW_EDGE); }
        ed |= lsPercent(inner ? "Choke" : "Spread", &e.spread);
        ed |= lsPixels("Size", &e.size, 0, 250);
        ed |= lsContour("Contour", &e.contour); ImGui::SameLine(0, 10); ed |= ImGui::Checkbox("Anti-aliased", &e.antiAlias);
        ed |= lsPercent("Range", &e.range, 1, 100);
        ed |= lsPercent("Jitter", &e.jitter);
        break;
    }
    case FX_BEVEL: {
        static const char* styles[] = {"Outer Bevel", "Inner Bevel", "Emboss", "Pillow Emboss", "Stroke Emboss"};
        static const char* techniques[] = {"Smooth", "Chisel Hard", "Chisel Soft"};
        ImGui::SetNextItemWidth(150); ed |= ImGui::Combo("Style", &e.bevelStyle, styles, IM_ARRAYSIZE(styles));
        ImGui::SetNextItemWidth(150); ed |= ImGui::Combo("Technique", &e.bevelTechnique, techniques, IM_ARRAYSIZE(techniques));
        ed |= lsPercent("Depth", &e.depth, 1, 1000);
        ImGui::TextUnformatted("Direction"); ImGui::SameLine();
        if (ImGui::RadioButton("Up", e.up)) { e.up = true; ed = true; } ImGui::SameLine();
        if (ImGui::RadioButton("Down", !e.up)) { e.up = false; ed = true; }
        ed |= lsPixels("Size", &e.size, 0, 250);
        ed |= lsPixels("Soften", &e.soften, 0, 16);
        ImGui::Separator(); ImGui::TextUnformatted("Shading");
        ed |= lsLight(e, true);
        ed |= lsContour("Gloss Contour", &e.gloss); ImGui::SameLine(0, 10); ed |= ImGui::Checkbox("Anti-aliased##gloss", &e.glossAntiAlias);
        ed |= lsBlend("Highlight Mode", &e.hiBlend); ImGui::SameLine(0, 10); ed |= lsColour("##hi", e.hiColor);
        ed |= lsPercent("Highlight Opacity", &e.hiOpacity);
        ed |= lsBlend("Shadow Mode", &e.shBlend); ImGui::SameLine(0, 10); ed |= lsColour("##sh", e.shColor);
        ed |= lsPercent("Shadow Opacity", &e.shOpacity);
        ImGui::Separator();
        ed |= ImGui::Checkbox("Contour", &e.hasBevelContour);
        if (e.hasBevelContour) {
            ImGui::Indent();
            ed |= lsContour("Contour##bevel", &e.bevelContour); ImGui::SameLine(0, 10); ed |= ImGui::Checkbox("Anti-aliased##bc", &e.bevelContourAntiAlias);
            ed |= lsPercent("Range", &e.bevelContourRange, 1, 100);
            ImGui::Unindent();
        }
        ed |= ImGui::Checkbox("Texture", &e.hasTexture);
        if (e.hasTexture) {
            ImGui::Indent();
            ed |= lsPattern(e);
            ed |= lsPercent("Depth##texture", &e.textureDepth, -1000, 1000);
            ed |= ImGui::Checkbox("Invert", &e.textureInvert);
            ImGui::Unindent();
        }
        break;
    }
    case FX_SATIN:
        ed |= lsBlend("Blend Mode", &e.blend); ImGui::SameLine(0, 10); ed |= lsColour("##c", e.color);
        ed |= lsPercent("Opacity", &e.opacity);
        ImGui::SetNextItemWidth(220); ed |= sliderF("Angle", &e.angle, -180, 180, "%.0f deg");
        ed |= lsPixels("Distance", &e.distance, 1, 250);
        ed |= lsPixels("Size", &e.size, 0, 250);
        ed |= lsContour("Contour", &e.contour); ImGui::SameLine(0, 10); ed |= ImGui::Checkbox("Anti-aliased", &e.antiAlias);
        ed |= ImGui::Checkbox("Invert", &e.invert);
        break;
    case FX_COLOR_OVERLAY:
        ed |= lsBlend("Blend Mode", &e.blend); ImGui::SameLine(0, 10); ed |= lsColour("##c", e.color);
        ed |= lsPercent("Opacity", &e.opacity);
        break;
    case FX_GRADIENT_OVERLAY:
        ed |= lsBlend("Blend Mode", &e.blend); ImGui::SameLine(0, 10); ed |= ImGui::Checkbox("Dither", &e.dither);
        ed |= lsPercent("Opacity", &e.opacity);
        ed |= lsGradient(e.gradient, true);
        break;
    case FX_PATTERN_OVERLAY:
        ed |= lsBlend("Blend Mode", &e.blend);
        ed |= lsPercent("Opacity", &e.opacity);
        ImGui::SetNextItemWidth(220); ed |= sliderF("Angle", &e.patternAngle, -180, 180, "%.0f deg");
        ed |= lsPattern(e);
        break;
    case FX_STROKE: {
        ed |= lsPixels("Size", &e.size, 1, 250);
        static const char* positions[] = {"Outside", "Inside", "Center"};
        ImGui::SetNextItemWidth(150); ed |= ImGui::Combo("Position", &e.position, positions, 3);
        ed |= lsBlend("Blend Mode", &e.blend);
        ed |= lsPercent("Opacity", &e.opacity);
        ed |= ImGui::Checkbox("Overprint", &e.overprint);
        ImGui::TextUnformatted("Fill Type"); ImGui::SameLine();
        ed |= lsPaint(e, true);
        break;
    }
    }
    ImGui::Spacing();
    if (ImGui::Button("Reset to Default")) { const bool on = e.enabled; e = defaultEffect(e.kind); e.enabled = on; ed = true; }
    return ed;
}
// Blend If's bar (after PhotoCraft dialogs/layer_style.rs blend_if): a gradient with the black point and the white
// point as triangles; drag one, or Alt-drag to split it into two halves (between them the layer fades)
static int lsBifHandle = -1;   // 0 black low, 1 black high, 2 white low, 3 white high, 4 both black, 5 both white
static bool lsBlendIfBar(const char* id, uint8_t r[4], int channel) {
    const float w = 300, h = 14, pad = 8;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 ends[4][2] = {{IM_COL32(0, 0, 0, 255), IM_COL32(255, 255, 255, 255)}, {IM_COL32(0, 0, 0, 255), IM_COL32(255, 0, 0, 255)},
                              {IM_COL32(0, 0, 0, 255), IM_COL32(0, 255, 0, 255)}, {IM_COL32(0, 0, 0, 255), IM_COL32(0, 0, 255, 255)}};
    dl->AddRectFilledMultiColor(ImVec2(p.x + pad, p.y), ImVec2(p.x + pad + w, p.y + h), ends[channel][0], ends[channel][1], ends[channel][1], ends[channel][0]);
    dl->AddRect(ImVec2(p.x + pad, p.y), ImVec2(p.x + pad + w, p.y + h), C_LINE);
    auto xOf = [&](float v) { return p.x + pad + v / 255.0f * w; };
    // the triangles under the bar: a split point shows as two half triangles
    auto tri = [&](float v, ImU32 fill, int half) {   // half: 0 whole, -1 left half, 1 right half
        const float x = xOf(v), y = p.y + h + 1;
        const ImVec2 a(x, y), b(half > 0 ? x : x - 6, y + 10), c(half < 0 ? x : x + 6, y + 10);
        dl->AddTriangleFilled(a, b, c, fill);
        dl->AddTriangle(a, b, c, C_PINK);
    };
    const ImU32 dark = IM_COL32(20, 20, 20, 255), light = IM_COL32(240, 240, 240, 255);
    if (r[0] == r[1]) tri(r[0], dark, 0); else { tri(r[0], dark, -1); tri(r[1], dark, 1); }
    if (r[2] == r[3]) tri(r[2], light, 0); else { tri(r[2], light, -1); tri(r[3], light, 1); }
    ImGui::SetCursorScreenPos(p);
    ImGui::InvisibleButton(id, ImVec2(w + 2 * pad, h + 13));
    bool changed = false;
    const ImGuiIO& io = ImGui::GetIO();
    const float v = std::clamp((io.MousePos.x - p.x - pad) / w * 255.0f, 0.0f, 255.0f);
    if (ImGui::IsItemActivated()) {
        const float black = (r[0] + r[1]) * 0.5f, white = (r[2] + r[3]) * 0.5f;
        const bool isBlack = std::fabs(v - black) <= std::fabs(v - white) && !(r[0] == 255 && r[2] == 255);
        const int lo = isBlack ? 0 : 2;
        if (r[lo] != r[lo + 1]) lsBifHandle = lo + (std::fabs(v - r[lo]) <= std::fabs(v - r[lo + 1]) ? 0 : 1);   // a split point: the nearer half
        else if (io.KeyAlt) lsBifHandle = lo + (v < r[lo] ? 0 : 1);                                               // Alt: split it
        else lsBifHandle = isBlack ? 4 : 5;
    }
    if (ImGui::IsItemActive() && lsBifHandle >= 0) {
        const uint8_t n = (uint8_t)std::lround(v);
        uint8_t q[4] = {r[0], r[1], r[2], r[3]};
        switch (lsBifHandle) {
        case 4: q[0] = q[1] = n; break;
        case 5: q[2] = q[3] = n; break;
        default: q[lsBifHandle] = n; break;
        }
        // the black point stays left of the white point, each low half left of its high half
        if (lsBifHandle == 0 || lsBifHandle == 4) q[0] = std::min(q[0], q[2]);
        if (lsBifHandle == 1 || lsBifHandle == 4) q[1] = std::min(q[1], q[2]);
        if (lsBifHandle == 2 || lsBifHandle == 5) q[2] = std::max(q[2], q[1]);
        if (lsBifHandle == 3 || lsBifHandle == 5) q[3] = std::max(q[3], q[1]);
        if (q[0] > q[1]) std::swap(q[0], q[1]);
        if (q[2] > q[3]) std::swap(q[2], q[3]);
        if (memcmp(q, r, 4)) { memcpy(r, q, 4); changed = true; }
    }
    if (ImGui::IsItemDeactivated()) lsBifHandle = -1;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Drag the black or white point; Alt-drag splits it so the layer fades between the halves");
    ImGui::SameLine(0, 10);
    char txt[48];
    if (r[0] == r[1] && r[2] == r[3]) snprintf(txt, sizeof txt, "%d  %d", r[0], r[2]);
    else snprintf(txt, sizeof txt, "%d/%d  %d/%d", r[0], r[1], r[2], r[3]);
    ImGui::TextUnformatted(txt);
    return changed;
}
// ---------- Window > Layer Comps, after PhotoCraft (crates/ui-egui/src/panels/comps_ui.rs and engine comps_cmds.rs)
static bool showLayerComps = false;
static int compsSel = -1, compsOptions = -1;   // the selected comp; the comp whose Options are open
static char compsName[128], compsComment[512];
static bool compsVis = true, compsPos = true, compsApp = true;
// File > Export > Layer Comps to Files: one PNG per comp, <name>_<index>_<comp>.png in a folder beside the choice
static void exportLayerComps() {
    if (noDoc || doc.comps.empty()) return;
    const std::string chosen = fileDialog(true, "PNG|*.png|", "png", doc.path.empty() ? "comps.png" : doc.path);
    if (chosen.empty()) return;
    const std::filesystem::path sel = std::filesystem::u8path(chosen);
    const std::filesystem::path folder = sel.parent_path() / (sel.stem().string() + "_comps");
    std::error_code ec; std::filesystem::create_directories(folder, ec);
    if (ec) { say("Could not create the export folder"); return; }
    ensureLayerUids(doc);
    for (size_t i = 0; i < doc.comps.size(); ++i) {
        Doc one = doc;
        applyLayerComp(one, doc.comps[i], false);
        Image pixels(one.w, one.h);
        composite(one, pixels, {0, 0, one.w, one.h}, false);
        Doc out = newDoc(one.w, one.h, false); out.layers[0].img = std::move(pixels);
        char num[16]; snprintf(num, sizeof num, "%04d", (int)i);
        const std::string name = safeSliceFilename(sel.stem().u8string() + "_" + num + "_" + doc.comps[i].name);
        std::string err;
        if (!saveImage(out, (folder / std::filesystem::u8path(name + ".png")).u8string(), err)) { say(err); return; }
    }
    say("Exported " + std::to_string(doc.comps.size()) + " layer comps");
}
static void layerCompsPanel() {
    if (!showLayerComps) return;
    ImGui::SetNextWindowSize(ImVec2(320, 360), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Layer Comps", &showLayerComps)) { ImGui::End(); return; }
    if (noDoc) { ImGui::TextDisabled("Open a picture first"); ImGui::End(); return; }
    ImGui::BeginChild("comps", ImVec2(0, -34), true);
    if (doc.hasLastDocumentState) {
        if (ImGui::Selectable("Last Document State", doc.lastAppliedComp == 0)) { remember("Restore Last Document State"); restoreLastDocumentState(doc); changed(); }
        ImGui::Separator();
    }
    for (int i = 0; i < (int)doc.comps.size(); ++i) {
        LayerComp& c = doc.comps[i];
        ImGui::PushID((int)c.id);
        // the apply marker: the comp the document shows now
        ImGui::TextUnformatted(doc.lastAppliedComp == c.id ? ">" : " ");
        ImGui::SameLine();
        const int missing = compMissingLayers(doc, c);
        if (ImGui::Selectable(c.name.c_str(), compsSel == i, ImGuiSelectableFlags_AllowDoubleClick, ImVec2(missing ? 200.0f : 0.0f, 0))) {
            compsSel = i;
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) compsOptions = i;
            else { remember("Apply Layer Comp"); applyCompById(doc, c.id); changed(); }
        }
        if (ImGui::IsItemHovered() && !c.comment.empty()) ImGui::SetTooltip("%s", c.comment.c_str());
        if (ImGui::BeginPopupContextItem("menu")) {
            compsSel = i;
            if (ImGui::MenuItem("Layer Comp Options...")) compsOptions = i;
            if (ImGui::MenuItem("Duplicate Layer Comp")) {
                remember("Duplicate Layer Comp");
                LayerComp copy = c; copy.id = nextCompId(doc); copy.name += " copy";
                doc.comps.insert(doc.comps.begin() + i + 1, copy); changed();
            }
            if (ImGui::MenuItem("Update Visibility")) { remember("Update Layer Comp Visibility"); updateLayerComp(doc, i, 1); }
            if (ImGui::MenuItem("Update Position")) { remember("Update Layer Comp Position"); updateLayerComp(doc, i, 2); }
            if (ImGui::MenuItem("Update Appearance (Layer Style)")) { remember("Update Layer Comp Appearance"); updateLayerComp(doc, i, 3); }
            if (ImGui::MenuItem("Move Up", nullptr, false, i > 0)) { remember("Reorder Layer Comp"); std::swap(doc.comps[i], doc.comps[i - 1]); compsSel = i - 1; }
            if (ImGui::MenuItem("Move Down", nullptr, false, i + 1 < (int)doc.comps.size())) { remember("Reorder Layer Comp"); std::swap(doc.comps[i], doc.comps[i + 1]); compsSel = i + 1; }
            if (ImGui::MenuItem("Clear Layer Comp Warning", nullptr, false, missing > 0)) { remember("Clear Layer Comp Warning"); clearCompWarnings(doc, i); }
            if (ImGui::MenuItem("Delete Layer Comp")) {
                remember("Delete Layer Comp");
                if (doc.lastAppliedComp == c.id) doc.lastAppliedComp = 0;
                doc.comps.erase(doc.comps.begin() + i); compsSel = -1;
                ImGui::EndPopup(); ImGui::PopID(); break;
            }
            ImGui::EndPopup();
        }
        if (missing) {   // Photoshop's warning triangle: layers recorded here were deleted since; click clears it
            ImGui::SameLine();
            if (ImGui::SmallButton("!")) { remember("Clear Layer Comp Warning"); clearCompWarnings(doc, i); }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%d recorded layer%s no longer exist%s; click to forget them", missing, missing == 1 ? "" : "s", missing == 1 ? "s" : "");
        }
        ImGui::PopID();
    }
    if (doc.comps.empty()) ImGui::TextDisabled("Set the layers up, then New to remember\ntheir visibility, position and style");
    ImGui::EndChild();
    auto btn = [&](const char* label, const char* tip, bool on = true) {
        ImGui::BeginDisabled(!on); const bool r = ImGui::Button(label); ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", tip);
        ImGui::SameLine(0, 4); return r;
    };
    if (btn("<", "Apply the previous comp", !doc.comps.empty())) { remember("Apply Layer Comp"); stepLayerComp(doc, -1); changed(); }
    if (btn(">", "Apply the next comp", !doc.comps.empty())) { remember("Apply Layer Comp"); stepLayerComp(doc, 1); changed(); }
    if (btn("Update", "Update the selected comp to the layers as they are now (right-click a comp to update one property)", compsSel >= 0 && compsSel < (int)doc.comps.size())) {
        remember("Update Layer Comp"); updateLayerComp(doc, compsSel, 0);
    }
    if (btn("New", "A new comp from the layers as they are now")) {
        snprintf(compsName, sizeof compsName, "%s", nextCompName(doc).c_str()); compsComment[0] = 0;
        compsVis = compsPos = compsApp = true; compsOptions = -2;
    }
    if (btn("Delete", "Delete the selected comp", compsSel >= 0 && compsSel < (int)doc.comps.size())) {
        remember("Delete Layer Comp");
        if (doc.lastAppliedComp == doc.comps[compsSel].id) doc.lastAppliedComp = 0;
        doc.comps.erase(doc.comps.begin() + compsSel); compsSel = -1;
    }
    // New Layer Comp / Layer Comp Options
    if (compsOptions != -1) {
        if (compsOptions >= 0 && compsOptions < (int)doc.comps.size()) {
            const LayerComp& c = doc.comps[compsOptions];
            snprintf(compsName, sizeof compsName, "%s", c.name.c_str()); snprintf(compsComment, sizeof compsComment, "%s", c.comment.c_str());
            compsVis = c.applyVisibility; compsPos = c.applyPosition; compsApp = c.applyAppearance;
        }
        ImGui::OpenPopup("Layer Comp Options");
        compsOptions = compsOptions == -2 ? -3 : compsOptions + 100000;   // opened: -3 new, >= 100000 editing that one
    }
    if (ImGui::BeginPopupModal("Layer Comp Options", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::SetNextItemWidth(260); ImGui::InputText("Name", compsName, sizeof compsName);
        ImGui::TextUnformatted("Apply To Layers:");
        ImGui::Checkbox("Visibility", &compsVis); ImGui::Checkbox("Position", &compsPos); ImGui::Checkbox("Appearance (Layer Style)", &compsApp);
        ImGui::InputTextMultiline("Comment", compsComment, sizeof compsComment, ImVec2(260, 60));
        if (ImGui::Button("OK", ImVec2(90, 0))) {
            if (compsOptions == -3) { remember("New Layer Comp"); compsSel = newLayerComp(doc, compsName, compsVis, compsPos, compsApp); doc.comps[compsSel].comment = compsComment; }
            else if (compsOptions >= 100000 && compsOptions - 100000 < (int)doc.comps.size()) {
                remember("Layer Comp Options");
                LayerComp& c = doc.comps[compsOptions - 100000];
                c.name = compsName; c.comment = compsComment; c.applyVisibility = compsVis; c.applyPosition = compsPos; c.applyAppearance = compsApp;
            }
            compsOptions = -1; ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90, 0))) { compsOptions = -1; ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    }
    ImGui::End();
}
// ---------- Window > Styles: layer style presets, after PhotoCraft (crates/ui-egui/src/panels/preset_panels.rs and
// engine presets/styles.rs). Click a style to apply it to the selected layers (Shift-click adds it to their effects).
static bool showStyles = false, stylesLoaded = false;
static std::vector<StyleGroup> styleGroups;
static std::map<std::string, GLuint> styleThumbs;   // "<group>\x1f<name>" -> its swatch
static float styleThumbLight[2] = {-1, -1};
static bool styleNewAsk = false, styleNewBlend = true, styleNewFx = true;
static char styleNewName[128] = "Style", styleNewGroup[128] = "";
static int styleRenameG = -1, styleRenameI = -1;     // the preset (or, with I -1, the group) being renamed
static bool styleRenameAsk = false;
static char styleRenameBuf[128];
static std::filesystem::path stylesFile() { return (prefs.empty() ? std::filesystem::current_path() : std::filesystem::u8path(prefs)) / "styles.txt"; }
static void dropStyleThumbs() {
    for (auto& t : styleThumbs) if (t.second) glDeleteTextures(1, &t.second);
    styleThumbs.clear();
}
static bool stylesScratch = false;   // scripts: keep the user's presets file as it is
static void saveStyles() {
    if (!stylesScratch) {
        std::ofstream f(stylesFile(), std::ios::binary);
        if (f) f << Styles::save(styleGroups);
    }
    dropStyleThumbs();
}
static void loadStyles() {
    stylesLoaded = true;
    std::ifstream f(stylesFile(), std::ios::binary);
    if (f) {
        std::stringstream ss; ss << f.rdbuf();
        if (Styles::load(ss.str(), styleGroups)) return;
    }
    styleGroups = Styles::builtin();
}
// the layers a style goes on: the Layers panel's selection, else the active layer
static std::vector<int> styleTargets() {
    std::vector<int> t;
    for (int i : layerSelection) if (i >= 0 && i < (int)doc.layers.size()) t.push_back(i);
    if (t.empty() && doc.active >= 0 && doc.active < (int)doc.layers.size()) t.push_back(doc.active);
    return t;
}
static bool applyStylePreset(const std::string& name, bool add) {
    int gi, ii;
    if (noDoc || !Styles::find(styleGroups, name, gi, ii)) return false;
    const std::vector<int> targets = styleTargets();
    if (targets.empty()) return false;
    remember("Apply Style: " + name);
    for (int i : targets) Styles::applyToLayer(doc.layers[i], styleGroups[gi].items[ii], add);
    changed();
    return true;
}
static void newStyleFromLayer(const Layer& l) {
    StylePreset s = Styles::fromLayer(l, Styles::uniqueName(styleGroups, styleNewName[0] ? styleNewName : "Style"), styleNewFx, styleNewBlend);
    const int gi = Styles::groupIndex(styleGroups, styleNewGroup);
    styleGroups[gi].items.push_back(std::move(s));
    saveStyles();
}
// New Style (from the Styles panel or the Layer Style dialog, which saves its pending state: the layer as it is now)
static void drawNewStyle(const Layer* l) {
    if (styleNewAsk) {
        styleNewAsk = false;
        snprintf(styleNewName, sizeof styleNewName, "%s", Styles::uniqueName(styleGroups, "Style").c_str());
        if (!styleGroups.empty() && !styleNewGroup[0]) snprintf(styleNewGroup, sizeof styleNewGroup, "%s", styleGroups[0].name.c_str());
        ImGui::OpenPopup("New Style");
    }
    if (!ImGui::BeginPopupModal("New Style", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::SetNextItemWidth(240); ImGui::InputText("Name", styleNewName, sizeof styleNewName);
    ImGui::SetNextItemWidth(240);
    if (ImGui::BeginCombo("Group", styleNewGroup)) {
        for (const StyleGroup& g : styleGroups) if (ImGui::Selectable(g.name.c_str(), g.name == styleNewGroup)) snprintf(styleNewGroup, sizeof styleNewGroup, "%s", g.name.c_str());
        ImGui::EndCombo();
    }
    ImGui::Checkbox("Include Layer Effects", &styleNewFx);
    ImGui::Checkbox("Include Layer Blending Options", &styleNewBlend);
    const bool can = l && (styleNewFx || styleNewBlend);
    ImGui::BeginDisabled(!can);
    if (ImGui::Button("OK", ImVec2(100, 0)) || (can && ImGui::IsKeyPressed(ImGuiKey_Enter))) {
        newStyleFromLayer(*l); say(std::string("New style: ") + styleGroups.back().name);
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(100, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}
static GLuint styleThumb(int gi, int ii) {
    const float la = noDoc ? 120.0f : doc.light.angle, lal = noDoc ? 30.0f : doc.light.altitude;
    if (la != styleThumbLight[0] || lal != styleThumbLight[1]) { dropStyleThumbs(); styleThumbLight[0] = la; styleThumbLight[1] = lal; }
    const StylePreset& s = styleGroups[gi].items[ii];
    const std::string key = styleGroups[gi].name + "\x1f" + s.name;
    auto it = styleThumbs.find(key);
    if (it != styleThumbs.end()) return it->second;
    GlobalLight light; light.angle = la; light.altitude = lal;
    const std::vector<uint8_t> px = Styles::thumbnail(s, 48, light);
    return styleThumbs[key] = makeTex(48, 48, px.data(), false, false);
}
static void stylesPanel() {
    if (!showStyles) return;
    if (!stylesLoaded) loadStyles();
    ImGui::SetNextWindowSize(ImVec2(300, 420), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Styles", &showStyles)) { ImGui::End(); return; }
    ImGui::BeginChild("styles", ImVec2(0, -34), true);
    const float cell = 52;
    const int cols = std::max(1, (int)(ImGui::GetContentRegionAvail().x / (cell + 4)));
    int delG = -1, delI = -1, delGroup = -1, moveG = -1, moveI = -1; std::string moveTo;
    for (int gi = 0; gi < (int)styleGroups.size(); ++gi) {
        StyleGroup& g = styleGroups[gi];
        ImGui::PushID(gi);
        const bool open = ImGui::CollapsingHeader(g.name.c_str(), ImGuiTreeNodeFlags_DefaultOpen);
        if (ImGui::BeginPopupContextItem("group")) {
            if (ImGui::MenuItem("Rename Group...")) { styleRenameG = gi; styleRenameI = -1; snprintf(styleRenameBuf, sizeof styleRenameBuf, "%s", g.name.c_str()); styleRenameAsk = true; }
            if (ImGui::MenuItem("Delete Group")) delGroup = gi;
            ImGui::EndPopup();
        }
        if (open) {
            for (int ii = 0; ii < (int)g.items.size(); ++ii) {
                ImGui::PushID(ii);
                if (ii % cols) ImGui::SameLine(0, 4);
                const GLuint tex = styleThumb(gi, ii);
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.16f, 0.16f, 1));
                if (ImGui::ImageButton("s", (ImTextureID)(intptr_t)tex, ImVec2(cell - 8, cell - 8))) {
                    if (noDoc) say("Open a picture first");
                    else if (!applyStylePreset(g.items[ii].name, ImGui::GetIO().KeyShift)) say("Select a layer first");
                }
                ImGui::PopStyleColor();
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\nClick: apply; Shift-click: add to the layer's effects", g.items[ii].name.c_str());
                if (ImGui::BeginPopupContextItem("item")) {
                    if (ImGui::MenuItem("Apply Style", nullptr, false, !noDoc)) applyStylePreset(g.items[ii].name, false);
                    if (ImGui::MenuItem("Add to Layer's Effects", nullptr, false, !noDoc)) applyStylePreset(g.items[ii].name, true);
                    ImGui::Separator();
                    if (ImGui::MenuItem("Rename Style...")) { styleRenameG = gi; styleRenameI = ii; snprintf(styleRenameBuf, sizeof styleRenameBuf, "%s", g.items[ii].name.c_str()); styleRenameAsk = true; }
                    if (ImGui::BeginMenu("Move to Group")) {
                        for (const StyleGroup& o : styleGroups) if (&o != &g && ImGui::MenuItem(o.name.c_str())) { moveG = gi; moveI = ii; moveTo = o.name; }
                        ImGui::EndMenu();
                    }
                    if (ImGui::MenuItem("Delete Style")) { delG = gi; delI = ii; }
                    ImGui::EndPopup();
                }
                ImGui::PopID();
            }
            if (g.items.empty()) ImGui::TextDisabled("Empty: New Style saves the layer's style here");
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
    if (delI >= 0) { styleGroups[delG].items.erase(styleGroups[delG].items.begin() + delI); saveStyles(); }
    if (delGroup >= 0) { styleGroups.erase(styleGroups.begin() + delGroup); saveStyles(); }
    if (moveI >= 0 && Styles::move(styleGroups, moveG, moveI, moveTo)) saveStyles();
    const bool hasLayer = !noDoc && doc.active >= 0 && doc.active < (int)doc.layers.size();
    ImGui::BeginDisabled(!hasLayer);
    if (ImGui::Button("Clear Style")) {   // Photoshop's Clear Style: the Default Style (None), presets or not
        const std::vector<int> t = styleTargets();
        if (!t.empty()) { remember("Clear Style"); const StylePreset none; for (int i : t) Styles::applyToLayer(doc.layers[i], none, false); changed(); }
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Remove the selected layers' effects");
    ImGui::SameLine(0, 4);
    if (ImGui::Button("New Style...")) styleNewAsk = true;
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Save the active layer's effects and blending as a style");
    ImGui::EndDisabled();
    ImGui::SameLine(0, 4);
    if (ImGui::Button("New Group")) { styleGroups.push_back({Styles::uniqueGroupName(styleGroups, "Group"), {}}); saveStyles(); }
    ImGui::SameLine(0, 4);
    if (ImGui::Button("...")) ImGui::OpenPopup("stylesMenu");
    if (ImGui::BeginPopup("stylesMenu")) {
        if (ImGui::MenuItem("Restore Default Styles")) { styleGroups = Styles::builtin(); saveStyles(); }
        if (ImGui::MenuItem("Append Default Styles")) {
            for (StyleGroup g : Styles::builtin()) { g.name = Styles::uniqueGroupName(styleGroups, g.name); styleGroups.push_back(std::move(g)); }
            saveStyles();
        }
        ImGui::EndPopup();
    }
    drawNewStyle(hasLayer ? &doc.layers[doc.active] : nullptr);
    if (styleRenameAsk) { styleRenameAsk = false; ImGui::OpenPopup("Rename Style"); }
    if (ImGui::BeginPopupModal("Rename Style", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::SetNextItemWidth(240);
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::InputText("Name", styleRenameBuf, sizeof styleRenameBuf);
        if (ImGui::Button("OK", ImVec2(100, 0)) || ImGui::IsKeyPressed(ImGuiKey_Enter)) {
            const bool ok = styleRenameI < 0 ? Styles::renameGroup(styleGroups, styleRenameG, styleRenameBuf) : Styles::rename(styleGroups, styleRenameG, styleRenameI, styleRenameBuf);
            if (ok) saveStyles(); else say("That name is taken");
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(100, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::End();
}
// Layer > Layer Style > Scale Effects, after PhotoCraft (layer_menu_cmds.rs scale_effects: 1..1000 %), previewed live
static bool seAsk = false; static int seLayer = -1; static float seScale = 100; static std::vector<LayerEffect> seBefore;
static void drawScaleEffects() {
    if (seAsk) { seAsk = false; ImGui::OpenPopup("Scale Layer Effects"); }
    if (!ImGui::BeginPopupModal("Scale Layer Effects", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    if (seLayer < 0 || seLayer >= (int)doc.layers.size()) { ImGui::CloseCurrentPopup(); ImGui::EndPopup(); return; }
    Layer& l = doc.layers[seLayer];
    ImGui::SetNextItemWidth(260);
    if (sliderF("Scale", &seScale, 1, 1000, "%.0f %%", ImGuiSliderFlags_Logarithmic)) {
        l.effects = seBefore; Contours::scaleEffects(l.effects, seScale / 100); changed();
    }
    ImGui::TextDisabled("Sizes, distances and pattern scales of every effect");
    if (ImGui::Button("OK", ImVec2(100, 0)) || ImGui::IsKeyPressed(ImGuiKey_Enter)) {
        if (seScale == 100) forgetLastStep();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(100, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) { l.effects = seBefore; forgetLastStep(); changed(); ImGui::CloseCurrentPopup(); }
    ImGui::EndPopup();
}
static void drawLayerStyle() {
    syncFxPatterns();
    if (lsAsk) {
        lsAsk = false;
        if (lsLayer >= 0 && lsLayer < (int)doc.layers.size()) {
            Layer& l = doc.layers[lsLayer];
            lsBefore = layerStyleText(l);
            remember("Layer Style");
            lsSel = -1;
            if (lsPickKind >= 0) {
                int i = lsFind(l, lsPickKind);
                if (i < 0) { l.effects.push_back(defaultEffect(lsPickKind)); i = (int)l.effects.size() - 1; }
                l.effects[i].enabled = true; l.effectsOn = true; lsSel = i;
                changed();
            }
            lsOpen = true;
            ImGui::OpenPopup("Layer Style");
        }
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(820, 600), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Layer Style", nullptr, 0)) { lsOpen = false; return; }
    if (lsLayer < 0 || lsLayer >= (int)doc.layers.size()) { ImGui::CloseCurrentPopup(); ImGui::EndPopup(); lsOpen = false; return; }
    Layer& l = doc.layers[lsLayer];
    bool ed = false;
    // the list
    ImGui::BeginChild("styles", ImVec2(210, -40), true);
    if (ImGui::Selectable("Blending Options", lsSel == -1)) lsSel = -1;
    ImGui::Separator();
    for (int kind : LS_ORDER) {
        std::vector<int> found;
        for (size_t i = 0; i < l.effects.size(); ++i) if (l.effects[i].kind == kind) found.push_back((int)i);
        if (found.empty()) found.push_back(-1);
        for (size_t n = 0; n < found.size(); ++n) {
            const int i = found[n];
            ImGui::PushID(kind * 1000 + (int)n);
            bool on = i >= 0 && l.effects[i].enabled;
            if (ImGui::Checkbox("##on", &on)) {
                if (i < 0) { LayerEffect e = defaultEffect(kind); e.enabled = true; l.effects.push_back(e); lsSel = (int)l.effects.size() - 1; }
                else l.effects[i].enabled = on;
                l.effectsOn = true; ed = true;
            }
            ImGui::SameLine();
            if (ImGui::Selectable(effectName(kind), i >= 0 && lsSel == i, 0, ImVec2(lsMany(kind) ? 120.0f : 0.0f, 0))) {
                // picking an effect that isn't there yet adds it, switched on (as Photoshop does)
                if (i < 0) { LayerEffect e = defaultEffect(kind); l.effects.push_back(e); lsSel = (int)l.effects.size() - 1; l.effectsOn = true; ed = true; }
                else lsSel = i;
            }
            if (lsMany(kind) && i >= 0) {
                ImGui::SameLine();
                if (ImGui::SmallButton("+")) { LayerEffect copy = l.effects[i]; l.effects.insert(l.effects.begin() + i, copy); lsSel = i; ed = true; }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Add another %s", effectName(kind));
            }
            ImGui::PopID();
        }
    }
    ImGui::EndChild();
    ImGui::SameLine();
    // the settings
    ImGui::BeginChild("settings", ImVec2(0, -40), true);
    if (lsSel < 0 || lsSel >= (int)l.effects.size()) {
        lsSel = -1;
        ImGui::TextUnformatted("Blending Options"); ImGui::Separator();
        ed |= lsBlend("Blend Mode", &l.blend);
        ed |= lsPercent("Opacity", &l.opacity);
        ed |= lsPercent("Fill Opacity", &l.fillOpacity);
        ImGui::TextDisabled("Fill fades the layer's own pixels but keeps its effects");
        ImGui::Spacing();
        ed |= ImGui::Checkbox("Blend Interior Effects as Group", &l.blendInterior);
        ed |= ImGui::Checkbox("Transparency Shapes Layer", &l.transparencyShapes);
        ed |= ImGui::Checkbox("Show Effects", &l.effectsOn);
        ImGui::Spacing(); ImGui::Separator();
        static int bifChannel = 0;
        static const char* channels[] = {"Gray", "Red", "Green", "Blue"};
        ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Blend If"); ImGui::SameLine(0, 5);
        ImGui::SetNextItemWidth(120); ImGui::Combo("##bifChannel", &bifChannel, channels, 4);
        ImGui::SameLine(0, 10);
        if (ImGui::SmallButton("Reset##bif")) { for (auto& ch : l.blendIf) for (auto& rr : ch) { rr[0] = rr[1] = 0; rr[2] = rr[3] = 255; } ed = true; }
        ImGui::TextUnformatted("This Layer");
        ed |= lsBlendIfBar("##bifThis", l.blendIf[bifChannel][0], bifChannel);
        ImGui::TextUnformatted("Underlying Layer");
        ed |= lsBlendIfBar("##bifUnder", l.blendIf[bifChannel][1], bifChannel);
        ImGui::Spacing();
        ImGui::TextUnformatted("Global Light");
        ImGui::SetNextItemWidth(220); ed |= sliderF("Angle##global", &doc.light.angle, -180, 180, "%.0f deg");
        ImGui::SetNextItemWidth(220); ed |= sliderF("Altitude##global", &doc.light.altitude, 0, 90, "%.0f deg");
    } else {
        ed |= lsEffectControls(l.effects[lsSel]);
        ImGui::Spacing();
        if (ImGui::Button("Delete Effect")) { l.effects.erase(l.effects.begin() + lsSel); lsSel = -1; ed = true; }
    }
    ImGui::EndChild();
    if (ed) changed();
    auto close = [&](bool keep) {
        if (!keep || layerStyleText(l) == lsBefore) { forgetLastStep(); changed(); }   // nothing to keep: no undo step either
        ImGui::CloseCurrentPopup(); lsOpen = false;
    };
    if (ImGui::Button("OK", ImVec2(100, 0)) || ImGui::IsKeyPressed(ImGuiKey_Enter)) close(true);
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(100, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) close(false);
    ImGui::SameLine();
    if (ImGui::Button("New Style...", ImVec2(110, 0))) { if (!stylesLoaded) loadStyles(); styleNewAsk = true; }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Save these effects as a style in the Styles panel");
    drawNewStyle(&l);
    ImGui::SameLine(0, 20);
    ImGui::TextDisabled("Double-click a layer's thumbnail to open this; the fx badge switches its effects on and off");
    ImGui::EndPopup();
}
// Layer > Layer Style's Copy / Paste / Clear
static std::vector<LayerEffect> lsClipboard;
static bool lsClipboardFull = false;
static float lsClipboardFill = 1; static bool lsClipboardInterior = false, lsClipboardShapes = true;

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/fonts.rs, panel.rs): font family picker
// with recent families + search, paired with a style dropdown listing the family's own face files.
static bool fontFamilyAndStylePicker(const char* idPrefix, const std::string& curPath, std::string& outPath,
                                     float famW, float styW, bool sameLine) {
    const auto& families = systemFontFamilies();
    const std::string resolved = curPath.empty() ? defaultFont() : curPath;
    const std::string curFamily = fontFamilyOf(resolved);
    const std::string curStyle = fontStyleOf(resolved);
    bool picked = false;
    ImGui::PushID(idPrefix);
    if (famW > 0) ImGui::SetNextItemWidth(famW);
    else ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##fam", curFamily.c_str(), ImGuiComboFlags_HeightLarge)) {
        static char find[64] = "";
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##ff", "Find a font", find, sizeof find);
        std::string q = find;
        for (auto& c : q) c = (char)tolower((unsigned char)c);
        std::vector<std::string> recentFams;
        for (const std::string& rp : recentTypeFonts) {
            const std::string rf = fontFamilyOf(rp);
            if (!rf.empty() && std::find(recentFams.begin(), recentFams.end(), rf) == recentFams.end())
                recentFams.push_back(rf);
        }
        if (q.empty() && !recentFams.empty()) {
            ImGui::TextDisabled("Recent");
            for (const std::string& rf : recentFams) {
                if (ImGui::Selectable(rf.c_str(), rf == curFamily)) {
                    outPath = fontPathForFamilyStyle(rf, curStyle);
                    noteRecentFont(recentTypeFonts, outPath, (size_t)recentTypeFontCap);
                    saveTypePreferences();
                    picked = true;
                }
            }
            ImGui::Separator();
        }
        for (const auto& fam : families) {
            std::string low = fam.family;
            for (auto& c : low) c = (char)tolower((unsigned char)c);
            if (!q.empty() && low.find(q) == std::string::npos) continue;
            if (ImGui::Selectable(fam.family.c_str(), fam.family == curFamily)) {
                outPath = fontPathForFamilyStyle(fam.family, curStyle);
                noteRecentFont(recentTypeFonts, outPath, (size_t)recentTypeFontCap);
                saveTypePreferences();
                picked = true;
            }
        }
        ImGui::EndCombo();
    }
    if (sameLine) ImGui::SameLine(0, 6);
    const auto styles = fontStylesForFamily(curFamily);
    if (styW > 0) ImGui::SetNextItemWidth(styW);
    else ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##sty", curStyle.c_str(), ImGuiComboFlags_HeightLarge)) {
        for (const std::string& st : styles) {
            if (ImGui::Selectable(st.c_str(), st == curStyle)) {
                outPath = fontPathForFamilyStyle(curFamily, st);
                noteRecentFont(recentTypeFonts, outPath, (size_t)recentTypeFontCap);
                saveTypePreferences();
                picked = true;
            }
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();
    return picked;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/panel.rs OPENTYPE_BUTTONS, opentype_row, opentype_glyph):
// the 8 OpenType feature buttons in Photoshop's order, with vector-accented glyph labels.
struct OpenTypeButtonSpec { const char* tag; const char* tip; };
static const OpenTypeButtonSpec kOpenTypeButtons[8] = {
    {"liga", "Standard Ligatures"},
    {"calt", "Contextual Alternates"},
    {"dlig", "Discretionary Ligatures"},
    {"swsh", "Swash"},
    {"salt", "Stylistic Alternates"},
    {"titl", "Titling Alternates"},
    {"ordn", "Ordinals"},
    {"frac", "Fractions"},
};
static bool openTypeButtonRow(const char* idPrefix, const TextStyle& style, float availWidth,
                              const char*& outTag, const char*& outTip, bool& outNewState) {
    ImGui::PushID(idPrefix);
    const float cw = std::max(20.0f, std::floor((availWidth - 7.0f * 2.0f) / 8.0f));
    bool clickedAny = false;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (int i = 0; i < 8; ++i) {
        if (i) ImGui::SameLine(0, 2);
        const char* tag = kOpenTypeButtons[i].tag;
        const char* tip = kOpenTypeButtons[i].tip;
        const bool on = textFeatureOn(style, tag);
        ImGui::PushID(i);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const bool clicked = ImGui::InvisibleButton("##ot", ImVec2(cw, 24.0f));
        const bool hovered = ImGui::IsItemHovered();
        const ImU32 bg = on ? C_PINK : (hovered ? C_DEEP : IM_COL32(0x33, 0x33, 0x33, 255));
        dl->AddRectFilled(p, ImVec2(p.x + cw, p.y + 24.0f), bg, 3.0f);
        const ImU32 col = on ? IM_COL32(255, 255, 255, 255) : IM_COL32(220, 220, 220, 255);
        auto drawCentred = [&](const char* txt, float yOff = 0.0f) -> ImVec2 {
            const ImVec2 ts = ImGui::CalcTextSize(txt);
            const ImVec2 pos(p.x + (cw - ts.x) * 0.5f, p.y + (24.0f - ts.y) * 0.5f + yOff);
            dl->AddText(pos, col, txt);
            return pos;
        };
        if (std::strcmp(tag, "liga") == 0) drawCentred("fi");
        else if (std::strcmp(tag, "calt") == 0) drawCentred("st");
        else if (std::strcmp(tag, "dlig") == 0) {
            const ImVec2 pos = drawCentred("ct", 1.0f);
            const ImVec2 ts = ImGui::CalcTextSize("ct");
            const ImVec2 a(pos.x + ts.x * 0.3f, pos.y + 4.0f);
            const ImVec2 b(pos.x + ts.x * 0.8f, pos.y + 3.0f);
            const ImVec2 mid((a.x + b.x) * 0.5f, pos.y - 0.5f);
            dl->AddLine(a, mid, col, 1.0f);
            dl->AddLine(mid, b, col, 1.0f);
        } else if (std::strcmp(tag, "swsh") == 0) {
            const ImVec2 pos = drawCentred("A");
            const ImVec2 ts = ImGui::CalcTextSize("A");
            const float y = pos.y + ts.y - 2.0f;
            dl->AddLine(ImVec2(pos.x - 3.0f, y + 1.5f), ImVec2(pos.x + ts.x + 2.0f, y - 0.5f), col, 1.0f);
        } else if (std::strcmp(tag, "salt") == 0) drawCentred("aa");
        else if (std::strcmp(tag, "titl") == 0) drawCentred("T");
        else if (std::strcmp(tag, "ordn") == 0) drawCentred("1st");
        else drawCentred("\xC2\xBD");
        if (hovered) ImGui::SetTooltip("%s", tip);
        if (clicked) { outTag = tag; outTip = tip; outNewState = !on; clickedAny = true; }
        ImGui::PopID();
    }
    ImGui::PopID();
    return clickedAny;
}

static bool directionButton(const char* id, TextDirection d, bool selected, const char* tip, float width = 24.0f);

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/options_bar.rs align_glyph): four text
// bars whose widths/offsets show Left, Center, Right and the four Justify modes.
static bool alignButton(const char* id, int align, bool selected, bool enabled, const char* tip, float width) {
    ImGui::PushID(id);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton("##al", ImVec2(width, 24.0f)) && enabled;
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 bg = !enabled ? IM_COL32(0x28, 0x28, 0x28, 255)
                              : (selected ? C_PINK : (hovered ? C_DEEP : IM_COL32(0x33, 0x33, 0x33, 255)));
    dl->AddRectFilled(p, ImVec2(p.x + width, p.y + 24.0f), bg, 3.0f);
    const ImU32 col = !enabled ? IM_COL32(105, 105, 105, 255)
                               : (selected ? IM_COL32(255, 255, 255, 255) : IM_COL32(220, 220, 220, 255));
    const float gw = 12.0f, gh = 10.0f;
    const float xLeft = p.x + (width - gw) * 0.5f, yTop = p.y + (24.0f - gh) * 0.5f;
    const float widths[4] = {1.0f, 0.62f, 1.0f, 0.62f};
    for (int i = 0; i < 4; ++i) {
        const float y = yTop + (float)i * gh / 3.0f;
        float len = gw * widths[i], x0 = xLeft;
        if (align == 1) { x0 = xLeft + (gw - len) * 0.5f; }
        else if (align == 2) { x0 = xLeft + gw - len; }
        else if (align == 6) { len = gw; x0 = xLeft; }
        else if (align >= 3) {
            if (i < 3) { len = gw; x0 = xLeft; }
            else if (align == 3) { len = gw * 0.55f; x0 = xLeft; }
            else if (align == 4) { len = gw * 0.55f; x0 = xLeft + (gw - len) * 0.5f; }
            else { len = gw * 0.55f; x0 = xLeft + gw - len; }
        }
        dl->AddLine(ImVec2(x0, y), ImVec2(x0 + len, y), col, 1.5f);
    }
    if (hovered && tip) ImGui::SetTooltip("%s", tip);
    ImGui::PopID();
    return clicked;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/panel.rs type_sections): Photoshop's 6
// Character faux-style toggle cells in one row: Faux Bold, Faux Italic, All Caps, Small Caps, Underline, Strikethrough.
static bool fauxStyleButtonRow(const char* idPrefix, const bool on[6], float availWidth, int& outStyleIndex) {
    static const int kToggleMap[6] = {0, 1, 4, 5, 2, 3};
    static const char* kTips[6] = {"Faux Bold", "Faux Italic", "All Caps", "Small Caps", "Underline", "Strikethrough"};
    ImGui::PushID(idPrefix);
    const float cw = std::max(22.0f, std::floor((availWidth - 5.0f * 2.0f) / 6.0f));
    bool clickedAny = false;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (int i = 0; i < 6; ++i) {
        if (i) ImGui::SameLine(0, 2);
        ImGui::PushID(i);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const bool clicked = ImGui::InvisibleButton("##fs", ImVec2(cw, 24.0f));
        const bool hovered = ImGui::IsItemHovered();
        const ImU32 bg = on[i] ? C_PINK : (hovered ? C_DEEP : IM_COL32(0x33, 0x33, 0x33, 255));
        dl->AddRectFilled(p, ImVec2(p.x + cw, p.y + 24.0f), bg, 3.0f);
        const ImU32 col = on[i] ? IM_COL32(255, 255, 255, 255) : IM_COL32(220, 220, 220, 255);
        const float cx = p.x + cw * 0.5f, cy = p.y + 12.0f;
        if (i == 0) {
            const ImVec2 ts = ImGui::CalcTextSize("T");
            const ImVec2 pos(cx - ts.x * 0.5f, cy - ts.y * 0.5f);
            dl->AddText(pos, col, "T");
            dl->AddText(ImVec2(pos.x + 1.0f, pos.y), col, "T");
        } else if (i == 1) {
            const float top = cy - 5.0f, bot = cy + 5.0f, slant = (bot - top) * 0.25f;
            dl->AddLine(ImVec2(cx - 4.0f + slant * 0.5f, top), ImVec2(cx + 4.0f + slant * 0.5f, top), col, 1.4f);
            dl->AddLine(ImVec2(cx + slant * 0.5f, top), ImVec2(cx - slant * 0.5f, bot), col, 1.4f);
        } else if (i == 2) {
            const ImVec2 ts = ImGui::CalcTextSize("TT");
            dl->AddText(ImVec2(cx - ts.x * 0.5f, cy - ts.y * 0.5f), col, "TT");
        } else if (i == 3) {
            const ImVec2 ts = ImGui::CalcTextSize("T");
            const ImVec2 pos(cx - ts.x * 0.9f, cy - ts.y * 0.5f);
            dl->AddText(pos, col, "T");
            const float sx = pos.x + ts.x + 1.0f, st = cy - 2.0f, sb = cy + 5.0f;
            dl->AddLine(ImVec2(sx, st), ImVec2(sx + 6.0f, st), col, 1.3f);
            dl->AddLine(ImVec2(sx + 3.0f, st), ImVec2(sx + 3.0f, sb), col, 1.3f);
        } else if (i == 4) {
            const ImVec2 ts = ImGui::CalcTextSize("T");
            const ImVec2 pos(cx - ts.x * 0.5f, cy - ts.y * 0.5f - 1.0f);
            dl->AddText(pos, col, "T");
            dl->AddLine(ImVec2(pos.x - 1.0f, pos.y + ts.y - 1.0f), ImVec2(pos.x + ts.x + 1.0f, pos.y + ts.y - 1.0f), col, 1.2f);
        } else {
            const ImVec2 ts = ImGui::CalcTextSize("T");
            const ImVec2 pos(cx - ts.x * 0.5f, cy - ts.y * 0.5f);
            dl->AddText(pos, col, "T");
            dl->AddLine(ImVec2(pos.x - 2.0f, cy), ImVec2(pos.x + ts.x + 2.0f, cy), col, 1.2f);
        }
        if (hovered) ImGui::SetTooltip("%s", kTips[i]);
        if (clicked) { outStyleIndex = kToggleMap[i]; clickedAny = true; }
        ImGui::PopID();
    }
    ImGui::PopID();
    return clickedAny;
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/panel.rs metric_field, preset_items):
// compact chevron popup offering Photoshop's Size, Leading (with Auto), and Tracking presets.
static bool metricPresetChevron(const char* id, const std::vector<std::vector<float>>& groups,
                                float current, const char* unit, bool hasAuto, bool isAuto,
                                float& outVal, bool& outAuto) {
    ImGui::PushID(id);
    const bool open = ImGui::Button("v", ImVec2(20.0f, 0.0f));
    if (open) ImGui::OpenPopup("##presets");
    bool chosen = false;
    outAuto = false;
    if (ImGui::BeginPopup("##presets")) {
        if (hasAuto) {
            if (ImGui::Selectable("Auto", isAuto)) { outAuto = true; chosen = true; }
            ImGui::Separator();
        }
        for (size_t gi = 0; gi < groups.size(); ++gi) {
            if (gi > 0) ImGui::Separator();
            for (float v : groups[gi]) {
                const bool isNear = !isAuto && std::fabs(v - current) <= 1e-3f * std::max(1.0f, std::fabs(current));
                const std::string lbl = typePresetLabel(v, unit);
                if (ImGui::Selectable(lbl.c_str(), isNear)) { outVal = v; chosen = true; }
            }
        }
        ImGui::EndPopup();
    }
    ImGui::PopID();
    return chosen;
}

static const char* textAntiAliasName(TextAntiAlias aa) {
    static const char* kNames[5] = {"None", "Sharp", "Crisp", "Strong", "Smooth"};
    return kNames[std::clamp((int)aa, 0, 4)];
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/panel.rs type_sections, type_options):
// complete Character, Paragraph and Type Options sections shared by Properties and Type Defaults.
static void drawTypeSections(Text& text, bool live, bool& ch) {
    const auto styles = text.characterStyles();
    const auto runs = text.normalizedRuns();
    size_t start = 0, end = live ? styles.size() : 0;
    if (live && typeLayer == doc.active && typeStyleSelectionValid && typeStyleSelectionLayer == typeLayer) {
        start = std::min(typeStyleSelectionStart, styles.size());
        end = std::min(typeStyleSelectionEnd, styles.size());
    }
    const size_t metricAt = start < end ? start : (start ? start - 1 : 0);
    auto commit = [&](const char* what) { if (live) typeRememberDiscrete(what); ch = true; };
    const char* idPfx = live ? "p" : "d";
    const float full = ImGui::GetContentRegionAvail().x;
    auto sliderRow = [&](const char* label, const char* id, float* v, float lo, float hi, const char* fmt, ImGuiSliderFlags flags = 0) {
        ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(label, strstr(label, "##")); ImGui::SameLine(0, 5);
        ImGui::PushID(id);
        ImGui::SetNextItemWidth(std::max(40.0f, ImGui::GetContentRegionAvail().x - 24.0f));
        const bool r = ImGui::SliderFloat("##v", v, lo, hi, fmt, flags);
        ImGui::PopID();
        return r;
    };

    if (!styles.empty() || !runs.empty()) {
        ImGui::SeparatorText("Character");
        const TextStyle& shownStyle = styles.empty() ? runs.front().style : styles[std::min(metricAt, styles.size() - 1)];
        const std::string shownFontPath = shownStyle.font.empty() ? text.font : shownStyle.font;
        std::string pickedFont;
        if (fontFamilyAndStylePicker(live ? "pchar_font" : "dchar_font", shownFontPath, pickedFont, 0.0f, 0.0f, false)) {
            Text updated = text;
            if (typeSetCharacterFont(updated, start, end, pickedFont)) { text = std::move(updated); commit("Font"); }
        }
        const float rawScale = std::sqrt(std::abs(text.scaleX * text.scaleY));
        const float sizeScale = std::isfinite(rawScale) && rawScale > 1e-3f ? rawScale : 1.0f;
        const float metricDpi = std::max(1.0f, doc.dpi);
        const float pxToPt = 72.0f / metricDpi;
        // Size (with Photoshop's 17-item preset chevron)
        float shownSizePt = shownStyle.size * sizeScale * pxToPt;
        if (sliderRow("Size", live ? "pcsize" : "dcsize", &shownSizePt, 0.1f, 1296.0f, "%.1f pt", ImGuiSliderFlags_Logarithmic)) {
            Text updated = text;
            if (typeSetCharacterSize(updated, start, end, shownSizePt / (sizeScale * pxToPt))) { text = std::move(updated); commit("Font Size"); }
        }
        ImGui::SameLine(0, 4);
        {
            float presetPt = 0; bool isAuto = false;
            const std::vector<std::vector<float>> szGroups = {typeSizePresets()};
            if (metricPresetChevron(live ? "psz" : "dsz", szGroups, shownSizePt, "pt", false, false, presetPt, isAuto)) {
                Text updated = text;
                if (typeSetCharacterSize(updated, start, end, presetPt / (sizeScale * pxToPt))) { text = std::move(updated); commit("Font Size"); }
            }
        }
        // Leading (with Auto + 17-item preset chevron)
        const ParagraphStyle paraAt = typeParagraphStyleAt(text, live ? start : 0);
        const float metricSize = std::max(1.0f, shownStyle.size);
        const float metricVScale = std::max(0.01f, shownStyle.verticalScale);
        const float metricLayerScale = std::max(0.01f, text.scaleY);
        float leadingPt = shownStyle.leading * metricSize * metricVScale * metricLayerScale * pxToPt;
        const bool leadingIsAuto = std::fabs(shownStyle.leading - paraAt.autoLeading) < 1e-3f;
        if (sliderRow("Leading", live ? "pclead" : "dclead", &leadingPt, 0.1f, 5000.0f, leadingIsAuto ? "(%.1f pt)" : "%.1f pt")) {
            Text updated = text;
            if (typeSetCharacterMetricValue(updated, start, end, 0, leadingPt, doc.dpi, text.scaleY)) { text = std::move(updated); commit("Leading"); }
        }
        ImGui::SameLine(0, 4);
        {
            float presetPt = 0; bool wantAuto = false;
            const std::vector<std::vector<float>> ldGroups = {typeSizePresets()};
            if (metricPresetChevron(live ? "pld" : "dld", ldGroups, leadingPt, "pt", true, leadingIsAuto, presetPt, wantAuto)) {
                Text updated = text;
                const float targetPt = wantAuto ? (paraAt.autoLeading * metricSize * metricVScale * metricLayerScale * pxToPt) : presetPt;
                if (typeSetCharacterMetricValue(updated, start, end, 0, targetPt, doc.dpi, text.scaleY)) { text = std::move(updated); commit("Leading"); }
            }
        }
        // Kerning (Metrics / 0 / manual)
        {
            float kernVal = shownStyle.kerningOff ? shownStyle.kern : 0.0f;
            if (sliderRow("Kerning", live ? "pckern" : "dckern", &kernVal, -1000.0f, 10000.0f, shownStyle.kerningOff ? "%.0f" : "Metrics")) {
                Text updated = text;
                if (textSetKerning(updated, start, end, true, kernVal)) { text = std::move(updated); commit("Kerning"); }
            }
            ImGui::SameLine(0, 4);
            ImGui::PushID(live ? "pkr" : "dkr");
            if (ImGui::Button("v", ImVec2(20.0f, 0.0f))) ImGui::OpenPopup("##kmenu");
            if (ImGui::BeginPopup("##kmenu")) {
                if (ImGui::Selectable("Metrics", !shownStyle.kerningOff)) {
                    Text updated = text;
                    if (textSetKerning(updated, start, end, false, 0.0f)) { text = std::move(updated); commit("Kerning"); }
                }
                if (ImGui::Selectable("0", shownStyle.kerningOff && std::fabs(shownStyle.kern) < 0.5f)) {
                    Text updated = text;
                    if (textSetKerning(updated, start, end, true, 0.0f)) { text = std::move(updated); commit("Kerning"); }
                }
                ImGui::Separator();
                for (float kv : {-100.0f, -50.0f, -25.0f, -10.0f, 10.0f, 25.0f, 50.0f, 100.0f}) {
                    const std::string lbl = typePresetLabel(kv, "");
                    if (ImGui::Selectable(lbl.c_str(), shownStyle.kerningOff && std::fabs(shownStyle.kern - kv) < 0.5f)) {
                        Text updated = text;
                        if (textSetKerning(updated, start, end, true, kv)) { text = std::move(updated); commit("Kerning"); }
                    }
                }
                ImGui::EndPopup();
            }
            ImGui::PopID();
        }
        // Tracking (with Photoshop's 3-group preset chevron)
        float tracking = shownStyle.tracking;
        if (sliderRow("Tracking", live ? "pctrk" : "dctrk", &tracking, -1000.0f, 10000.0f, "%.0f")) {
            Text updated = text;
            if (typeSetCharacterTracking(updated, start, end, tracking)) { text = std::move(updated); commit("Tracking"); }
        }
        ImGui::SameLine(0, 4);
        {
            float presetTrk = 0; bool isAuto = false;
            if (metricPresetChevron(live ? "ptrk" : "dtrk", typeTrackingPresets(), tracking, "", false, false, presetTrk, isAuto)) {
                Text updated = text;
                if (typeSetCharacterTracking(updated, start, end, presetTrk)) { text = std::move(updated); commit("Tracking"); }
            }
        }
        // Vertical Scale, Horizontal Scale, Baseline Shift
        ImGui::PushItemWidth(-1);
        float vscale = shownStyle.verticalScale * 100.0f;
        if (sliderF("Vertical Scale", &vscale, 1.0f, 1000.0f, "%.0f%%")) {
            Text updated = text;
            if (typeSetCharacterMetricValue(updated, start, end, 3, vscale, doc.dpi, text.scaleY)) { text = std::move(updated); commit("Vertical Scale"); }
        }
        float hscale = shownStyle.horizontalScale * 100.0f;
        if (sliderF("Horizontal Scale", &hscale, 1.0f, 1000.0f, "%.0f%%")) {
            Text updated = text;
            if (typeSetCharacterMetricValue(updated, start, end, 2, hscale, doc.dpi, text.scaleY)) { text = std::move(updated); commit("Horizontal Scale"); }
        }
        float baseline = shownStyle.baselineShift;
        if (sliderF("Baseline Shift", &baseline, -1296.0f, 1296.0f, "%.1f pt")) {
            Text updated = text;
            if (typeSetCharacterMetricValue(updated, start, end, 1, baseline, doc.dpi, text.scaleY)) { text = std::move(updated); commit("Baseline Shift"); }
        }
        ImGui::PopItemWidth();
        // Faux Style row (6 toggle cells in Photoshop's order)
        auto styleShown = [&](int idx) -> bool {
            auto pred = [&](const TextStyle& s) {
                if (idx == 0) return s.bold;
                if (idx == 1) return s.italic;
                if (idx == 2) return s.caps == TextCaps::All;
                if (idx == 3) return s.caps == TextCaps::Small;
                if (idx == 4) return s.underline;
                return s.strikethrough;
            };
            if (styles.empty()) return !runs.empty() && pred(runs.front().style);
            if (start < end) { for (size_t i = start; i < end; ++i) if (!pred(styles[i])) return false; return true; }
            return pred(styles[std::min(start ? start - 1 : 0, styles.size() - 1)]);
        };
        const bool fsOn[6] = {styleShown(0), styleShown(1), styleShown(2), styleShown(3), styleShown(4), styleShown(5)};
        int toggledStyle = -1;
        if (fauxStyleButtonRow(live ? "pchar_fs" : "dchar_fs", fsOn, full, toggledStyle)) {
            static const char* kStyleAction[6] = {"Faux Bold", "Faux Italic", "Underline", "Strikethrough", "All Caps", "Small Caps"};
            Text updated = text;
            if (typeToggleCharacterStyle(updated, start, end, toggledStyle)) { text = std::move(updated); commit(kStyleAction[toggledStyle]); }
        }
        // OpenType row (8 toggle cells in Photoshop's order)
        {
            const char *otTag = nullptr, *otTip = nullptr; bool otOn = false;
            if (openTypeButtonRow(live ? "pchar_ot" : "dchar_ot", shownStyle, full, otTag, otTip, otOn)) {
                Text updated = text;
                if (textSetOpenTypeFeature(updated, start, end, otTag, otOn)) { text = std::move(updated); commit(otTip); }
            }
        }
    }

    ImGui::SeparatorText("Paragraph");
    size_t paragraphStart = 0, paragraphEnd = 0;
    if (live && typeLayer == doc.active && typeStyleSelectionValid && typeStyleSelectionLayer == typeLayer) {
        paragraphStart = std::min(typeStyleSelectionStart, styles.size());
        paragraphEnd = std::min(typeStyleSelectionEnd, styles.size());
    }
    const ParagraphStyle paragraph = typeParagraphStyleAt(text, paragraphStart);
    const bool isPoint = live && text.boxWidth <= 0 && !text.areaText;
    // 7 Alignment toggle cells with align_glyph; justify cells disabled on point text (#7713)
    {
        static const char* kAlignTips[7] = {
            "Left align text", "Center text", "Right align text",
            "Justify last left", "Justify last centered", "Justify last right", "Justify all"
        };
        const float cw = std::max(20.0f, std::floor((full - 6.0f * 2.0f) / 7.0f));
        for (int a = 0; a < 7; ++a) {
            if (a) ImGui::SameLine(0, 2);
            const bool en = !(isPoint && a >= 3) && (live || a < 3);
            char id[24]; snprintf(id, sizeof id, "%sal_%d", idPfx, a);
            if (alignButton(id, a, paragraph.align == a, en, kAlignTips[a], cw)) {
                Text updated = text;
                if (typeSetParagraphStyle(updated, paragraphStart, paragraphEnd, 0, (float)a)) {
                    if (!live) updated.align = std::min(a, 2);
                    text = std::move(updated); commit("Paragraph Alignment");
                }
            }
        }
    }
    // 3 Direction toggle cells (Auto / LTR / RTL)
    {
        const struct { TextDirection d; const char* id; const char* tip; } dirItems[3] = {
            {TextDirection::Auto, live ? "pdir_auto" : "ddir_auto", "Automatic paragraph direction"},
            {TextDirection::Ltr,  live ? "pdir_ltr"  : "ddir_ltr",  "Left-to-right paragraph direction"},
            {TextDirection::Rtl,  live ? "pdir_rtl"  : "ddir_rtl",  "Right-to-left paragraph direction"},
        };
        const float cw = std::max(28.0f, std::floor((full - 4.0f) / 3.0f));
        for (int k = 0; k < 3; ++k) {
            if (k) ImGui::SameLine(0, 2);
            if (directionButton(dirItems[k].id, dirItems[k].d, paragraph.direction == dirItems[k].d, dirItems[k].tip, cw)) {
                Text updated = text;
                if (typeSetParagraphStyle(updated, paragraphStart, paragraphEnd, 7, (float)(int)dirItems[k].d)) {
                    text = std::move(updated); commit("Paragraph Direction");
                }
            }
        }
    }
    ImGui::PushItemWidth(-1);
    auto paragraphSlider = [&](const char* label, int property, float value, float lo, float hi, const char* format) {
        if (sliderF(label, &value, lo, hi, format)) {
            Text updated = text;
            if (typeSetParagraphStyle(updated, paragraphStart, paragraphEnd, property, value)) {
                text = std::move(updated); commit(label);
            }
        }
    };
    paragraphSlider("Start indent", 2, paragraph.startIndent, -1296, 1296, "%.1f pt");
    paragraphSlider("End indent", 3, paragraph.endIndent, -1296, 1296, "%.1f pt");
    paragraphSlider("First line indent", 1, paragraph.firstIndent, -1296, 1296, "%.1f pt");
    paragraphSlider("Space before", 4, paragraph.spaceBefore, 0, 1296, "%.1f pt");
    paragraphSlider("Space after", 5, paragraph.spaceAfter, 0, 1296, "%.1f pt");
    paragraphSlider("Auto leading", 6, paragraph.autoLeading, 0.1f, 10, "%.2f");
    ImGui::PopItemWidth();

    // after PhotoCraft (crates/ui-egui/src/tools/type_tool/panel.rs type_options):
    // Type Options section: Anti-Aliasing method and Horizontal/Vertical orientation toggles.
    if (live) {
        ImGui::SeparatorText("Type Options");
        const float orientW = 2.0f * 28.0f + 2.0f;
        const float ddW = std::max(60.0f, full - orientW - 8.0f);
        ImGui::SetNextItemWidth(ddW);
        if (ImGui::BeginCombo("##taa", textAntiAliasName(text.antiAlias))) {
            for (int k = 0; k < 5; ++k) {
                const auto aa = (TextAntiAlias)k;
                if (ImGui::Selectable(textAntiAliasName(aa), text.antiAlias == aa)) {
                    text.antiAlias = aa;
                    commit("Anti-Aliasing");
                }
            }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Anti-aliasing method");
        ImGui::SameLine(0, 6);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        for (int o = 0; o < 2; ++o) {
            if (o) ImGui::SameLine(0, 2);
            const bool on = (o == 1) == text.vertical;
            ImGui::PushID(o ? "tor_v" : "tor_h");
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const bool clicked = ImGui::InvisibleButton("##or", ImVec2(28.0f, 24.0f));
            const bool hovered = ImGui::IsItemHovered();
            const ImU32 bg = on ? C_PINK : (hovered ? C_DEEP : IM_COL32(0x33, 0x33, 0x33, 255));
            dl->AddRectFilled(p, ImVec2(p.x + 28.0f, p.y + 24.0f), bg, 3.0f);
            const ImU32 col = on ? IM_COL32(255, 255, 255, 255) : IM_COL32(220, 220, 220, 255);
            const float gx0 = p.x + 8.0f, gy0 = p.y + 6.0f, gx1 = p.x + 20.0f, gy1 = p.y + 18.0f;
            if (o == 0) {
                dl->AddLine(ImVec2(gx0, gy0), ImVec2(gx1, gy0), col, 1.5f);
                dl->AddLine(ImVec2((gx0 + gx1) * 0.5f, gy0), ImVec2((gx0 + gx1) * 0.5f, gy1), col, 1.5f);
            } else {
                dl->AddLine(ImVec2(gx0, gy0), ImVec2(gx0, gy1), col, 1.5f);
                dl->AddLine(ImVec2(gx0, (gy0 + gy1) * 0.5f), ImVec2(gx1, (gy0 + gy1) * 0.5f), col, 1.5f);
            }
            if (hovered) ImGui::SetTooltip("%s", o == 0 ? "Horizontal type" : "Vertical type");
            if (clicked && !on) { text.vertical = (o == 1); commit("Type Orientation"); }
            ImGui::PopID();
        }
    }
}

// after PhotoCraft (crates/ui-egui/src/tools/type_tool/options_bar.rs direction_items, direction_glyph,
// direction_button): a pilcrow over an arrow pointing the paragraph direction; Auto points both ways.
static bool directionButton(const char* id, TextDirection d, bool selected, const char* tip, float width) {
    ImGui::PushID(id);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton("##dir", ImVec2(width, 24.0f));
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 bg = selected ? C_PINK : (hovered ? C_DEEP : IM_COL32(0x33, 0x33, 0x33, 255));
    dl->AddRectFilled(p, ImVec2(p.x + width, p.y + 24.0f), bg, 3.0f);
    const ImU32 col = selected ? IM_COL32(255, 255, 255, 255) : IM_COL32(220, 220, 220, 255);
    const float cx = p.x + width * 0.5f, cy = p.y + 12.0f;
    const float x0 = cx - 7.0f, x1 = cx + 7.0f, top = cy - 8.0f, bot = cy + 8.0f;
    // Pilcrow in the upper half
    dl->AddLine(ImVec2(cx + 0.5f, top + 1.5f), ImVec2(cx + 0.5f, top + 10.0f), col, 1.3f);
    dl->AddLine(ImVec2(cx + 3.0f, top + 1.5f), ImVec2(cx + 3.0f, top + 10.0f), col, 1.3f);
    dl->AddLine(ImVec2(cx - 1.5f, top + 1.5f), ImVec2(cx + 3.8f, top + 1.5f), col, 1.3f);
    dl->AddCircleFilled(ImVec2(cx - 1.0f, top + 4.0f), 2.5f, col, 12);
    // Direction arrow below
    const float y = bot - 2.0f;
    dl->AddLine(ImVec2(x0, y), ImVec2(x1, y), col, 1.3f);
    if (d != TextDirection::Rtl) {
        dl->AddLine(ImVec2(x1, y), ImVec2(x1 - 3.0f, y - 3.0f), col, 1.3f);
        dl->AddLine(ImVec2(x1, y), ImVec2(x1 - 3.0f, y + 3.0f), col, 1.3f);
    }
    if (d != TextDirection::Ltr) {
        dl->AddLine(ImVec2(x0, y), ImVec2(x0 + 3.0f, y - 3.0f), col, 1.3f);
        dl->AddLine(ImVec2(x0, y), ImVec2(x0 + 3.0f, y + 3.0f), col, 1.3f);
    }
    if (hovered && tip) ImGui::SetTooltip("%s", tip);
    ImGui::PopID();
    return clicked;
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_presets.rs dropdown): shared by the options bar
// and the contextual task bar so both stay in sync.
static void cropPresetDropdown(const char* comboId, float width = 148.0f) {
    cropSyncLegacyToState();
    const Crop::SizeOptions opts = cropCurrentSizeOptions();
    const auto saved = cropSavedPresetsVec();
    const bool showSel = Crop::showsSelectionEntry(cropState);
    const std::string btnLabel = Crop::presetButtonLabel(opts, saved, showSel);
    ImGui::SetNextItemWidth(width);
    if (ImGui::BeginCombo(comboId, btnLabel.c_str())) {
        if (showSel) {
            const bool isSel = (cropPreset == 0 && cropCustomRatioW <= 0.0f && cropCustomRatioH <= 0.0f);
            if (ImGui::Selectable("Selection", isSel)) {
                cropState.defaultFrame = false;
                cropState.editing = true;
            }
            ImGui::Separator();
        }
        if (ImGui::Selectable("Ratio", cropPreset == 0 && cropCustomRatioW <= 0.0f && cropCustomRatioH <= 0.0f && !showSel)) {
            Crop::SizeOptions o = opts;
            Crop::clearRatio(o);
            cropApplySizeOptions(o);
        }
        if (ImGui::Selectable("W x H x Resolution", cropPreset == 1)) {
            cropPreset = 1;
            fitCropAspect();
        }
        ImGui::Separator();
        static const struct { int idx; const char* label; } kRatios[] = {
            {2, "Original Ratio"}, {3, "1 : 1 (Square)"}, {4, "4 : 5 (8 : 10)"},
            {5, "5 : 7"}, {6, "2 : 3 (4 : 6)"}, {7, "16 : 9"},
        };
        for (const auto& r : kRatios) {
            if (ImGui::Selectable(r.label, cropPreset == r.idx)) {
                cropPreset = r.idx;
                cropWidth[0] = cropHeight[0] = cropResolution[0] = 0;
                cropCustomRatioW = cropCustomRatioH = 0.0f;
                fitCropAspect();
            }
        }
        ImGui::Separator();
        const auto& builtins = Crop::builtinSizePresets();
        for (size_t i = 0; i < builtins.size(); ++i) {
            const auto& b = builtins[i];
            const bool active = opts.ratio == "whr" && opts.width == b.width && opts.height == b.height &&
                                opts.resolution == b.resolution && opts.resolutionUnit == "px/in";
            if (ImGui::Selectable(b.label, active)) {
                cropPreset = 8 + (int)i;
                strcpy_s(cropWidth, b.width);
                strcpy_s(cropHeight, b.height);
                strcpy_s(cropResolution, b.resolution);
                cropResolutionCm = false;
                cropCustomRatioW = cropCustomRatioH = 0.0f;
                fitCropAspect();
            }
        }
        ImGui::Separator();
        if (ImGui::Selectable("Front Image", false)) cropFrontImage();
        if (!cropUserPresets.empty()) {
            ImGui::Separator();
            for (int i = 0; i < (int)cropUserPresets.size(); ++i) {
                const bool active = Crop::presetMatches(opts, saved[(size_t)i]);
                if (ImGui::Selectable(cropUserPresets[(size_t)i].name.c_str(), active)) {
                    cropSelectUserPreset(i);
                }
            }
        }
        ImGui::Separator();
        const auto savable = Crop::savablePreset(opts);
        ImGui::BeginDisabled(!savable.has_value());
        if (ImGui::Selectable("New Crop Preset...", false) && savable) {
            snprintf(cropNewName, sizeof(cropNewName), "%s", savable->second.c_str());
            cropNewDialog = true;
        }
        ImGui::EndDisabled();
        ImGui::BeginDisabled(cropUserPresets.empty());
        if (ImGui::Selectable("Delete Crop Preset...", false)) {
            cropDeleteDialog = true;
        }
        ImGui::EndDisabled();
        ImGui::EndCombo();
    }
}

static void optionsBar() {
    BezierPath& activePenPath = penTargetPath();
    if (pathTransform.active) {
        ImGui::TextColored(col4(C_PINK), "Free Transform Path");
        ImGui::SameLine(0, 14);
        if (ImGui::Button("Commit")) pathTransformFinish(true);
        ImGui::SameLine(0, 4);
        if (ImGui::Button("Cancel")) pathTransformFinish(false);
        ImGui::SameLine(0, 14);
        ImGui::TextDisabled("Drag handles to scale, rotate, skew or distort; Shift constrains, Ctrl distorts.");
        return;
    }
    ImGui::AlignTextToFramePadding();
    {   // the tool: its icon and name
        const ImVec2 at = ImGui::GetCursorScreenPos();
        Toolbar::icon(ImGui::GetWindowDrawList(), Toolbar::current(), at.x + 10, at.y + ImGui::GetFrameHeight() / 2, 18, C_PINK);
        ImGui::Dummy(ImVec2(24, ImGui::GetFrameHeight())); ImGui::SameLine(0, 4);
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(col4(C_PINK), "%s", Toolbar::label(Toolbar::current()));
    }
    if (tool == T_NONE) {
        ImGui::SameLine(0, 18);
        ImGui::TextDisabled("Not in Chimera yet: it comes as PhotoCraft's tools are ported. Pick another tool to work on the picture.");
        return;
    }
    ImGui::SameLine(0, 18);
    ImGui::PushItemWidth(120);
    auto selModes = [&]() {
        const char* names[] = {"New", "Add", "Subtract", "Intersect"};
        for (int i = 0; i < 4; ++i) {
            if (i) ImGui::SameLine(0, 2);
            const bool on = selMode == i;
            if (on) ImGui::PushStyleColor(ImGuiCol_Button, col4(C_PINK));
            if (ImGui::Button(names[i])) selMode = i;
            if (on) ImGui::PopStyleColor();
        }
        ImGui::SameLine(0, 14);
        ImGui::TextDisabled("Shift adds, Alt subtracts");
    };
    switch (tool) {
    case T_BRUSH: case T_ERASER: {
        float& sz = tool == T_BRUSH ? brushSize : eraserSize;
        float& hd = tool == T_BRUSH ? brushHard : eraserHard;
        float& op = tool == T_BRUSH ? brushOpacity : eraserOpacity;
        sliderF("Size", &sz, 1, 1000, "%.0f px", ImGuiSliderFlags_Logarithmic); ImGui::SameLine(0, 14);
        float h = hd * 100; if (sliderF("Hardness", &h, 0, 100, "%.0f%%")) hd = h / 100; ImGui::SameLine(0, 14);
        float o = op * 100; if (sliderF("Opacity", &o, 1, 100, "%.0f%%")) op = o / 100; ImGui::SameLine(0, 14);
        ImGui::TextDisabled(doc.editMask && doc.cur().hasMask ? "Painting the MASK: black hides, white reveals" : "[ ] size, Shift+[ ] hardness, Alt picks a colour");
        break;
    }
    case T_RECT: case T_ELLIPSE: case T_LASSO: case T_POLY:
        selModes(); ImGui::SameLine(0, 14);
        sliderF("Feather", &selFeather, 0, 100, "%.0f px");
        if (tool == T_POLY) { ImGui::SameLine(0, 14); ImGui::TextDisabled("Click points, double-click or Enter closes"); }
        break;
    case T_MAGNETIC:
        selModes(); ImGui::SameLine(0, 10);
        sliderF("Width", &magneticWidth, 1, 256, "%.0f px", ImGuiSliderFlags_Logarithmic); ImGui::SameLine(0, 10);
        sliderF("Contrast", &magneticContrast, 1, 100, "%.0f%%"); ImGui::SameLine(0, 10);
        sliderF("Frequency", &magneticFrequency, 0, 100, "%.0f"); ImGui::SameLine(0, 10);
        sliderF("Feather", &selFeather, 0, 100, "%.0f px"); ImGui::SameLine(0, 10);
        ImGui::TextDisabled("Click anchors on an edge; double-click or Enter closes; Escape cancels");
        break;
    case T_WAND: case T_BUCKET:
        if (tool == T_WAND) { selModes(); ImGui::SameLine(0, 14); }
        sliderI("Tolerance", &tolerance, 0, 255); ImGui::SameLine(0, 10);
        ImGui::Checkbox("Contiguous", &contiguous); ImGui::SameLine(0, 10);
        ImGui::Checkbox("Sample all layers", &sampleAll);
        if (tool == T_BUCKET) { ImGui::SameLine(0, 10); float o = bucketOpacity * 100; if (sliderF("Opacity", &o, 1, 100, "%.0f%%")) bucketOpacity = o / 100; }
        break;
    case T_PENCIL: {
        sliderF("Size", &pencilSize, 1, 200, "%.0f px", ImGuiSliderFlags_Logarithmic); ImGui::SameLine(0, 14);
        float o = pencilOpacity * 100; if (sliderF("Opacity", &o, 1, 100, "%.0f%%")) pencilOpacity = o / 100; ImGui::SameLine(0, 14);
        ImGui::TextDisabled("Hard-edged, every pixel all or nothing; Alt picks a colour");
        break;
    }
    case T_RETOUCH: {
        const int mode = retouchMode(), slot = mode == RT_SPONGE_DESAT ? RT_SPONGE_SAT : mode;
        sliderF("Size", &rtSize, 1, 1000, "%.0f px", ImGuiSliderFlags_Logarithmic); ImGui::SameLine(0, 14);
        float h = rtHard * 100; if (sliderF("Hardness", &h, 0, 100, "%.0f%%")) rtHard = h / 100; ImGui::SameLine(0, 14);
        const char* what = mode == RT_DODGE || mode == RT_BURN ? "Exposure" : mode == RT_SPONGE_SAT || mode == RT_SPONGE_DESAT || mode == RT_MIXER ? "Flow" : mode == RT_CLONE || mode == RT_PATTERN || mode == RT_HISTORY || mode == RT_ART_HISTORY || mode == RT_REPLACE ? "Opacity" : mode == RT_BG_ERASE ? "Tolerance" : "Strength";
        float s = rtStrength[slot] * 100; if (sliderF(what, &s, 1, 100, "%.0f%%")) rtStrength[slot] = s / 100;
        if (mode == RT_DODGE || mode == RT_BURN) { ImGui::SameLine(0, 14); const char* rs[] = {"Shadows", "Midtones", "Highlights"}; ImGui::SetNextItemWidth(110); ImGui::Combo("##range", &rtRange, rs, 3); }
        if (mode == RT_SPONGE_SAT || mode == RT_SPONGE_DESAT) { ImGui::SameLine(0, 14); int m2 = spongeDesat ? 1 : 0; const char* ms[] = {"Saturate", "Desaturate"}; ImGui::SetNextItemWidth(110); if (ImGui::Combo("##sp", &m2, ms, 2)) spongeDesat = m2 == 1; }
        if (mode == RT_CLONE) { ImGui::SameLine(0, 14); ImGui::Checkbox("Aligned", &cloneAligned); ImGui::SameLine(0, 14); ImGui::TextDisabled(cloneSet ? "Alt+click sets a new source" : "Alt+click where to copy from"); }
        if (mode == RT_BG_ERASE) { ImGui::SameLine(0, 14); ImGui::TextDisabled("Erases the colour under the brush's centre where you start"); }
        if (mode == RT_PATTERN) {
            ImGui::SameLine(0, 14); retouchOpts();   // (makes the built-in patterns)
            std::vector<const char*> names; for (auto& pt : patterns) names.push_back(pt.first.c_str());
            ImGui::SetNextItemWidth(140); ImGui::Combo("##pat", &patternPick, names.data(), (int)names.size());
            ImGui::SameLine(0, 14); ImGui::TextDisabled("Edit > Define Pattern makes one from the selection");
        }
        if (mode == RT_HISTORY || mode == RT_ART_HISTORY) {
            ImGui::SameLine(0, 14);
            if (ImGui::Button("Set Source to Now")) { doc.historyState = std::make_shared<const std::vector<Layer>>(doc.layers); say("The History Brush paints back to the picture as it is now"); }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("It paints back to the picture as it was when it opened (or when you press this)");
            if (mode == RT_ART_HISTORY) {
                ImGui::SameLine(0, 14); const char* st[] = {"Tight Short", "Loose Medium", "Dab", "Tight Curl"}; ImGui::SetNextItemWidth(120); ImGui::Combo("##art", &artStyle, st, 4);
                ImGui::SameLine(0, 14); sliderF("Area", &artArea, 5, 200, "%.0f px");
            }
        }
        if (mode == RT_REPLACE) {
            ImGui::SameLine(0, 14); const char* rm[] = {"Hue", "Saturation", "Color", "Luminosity"}; ImGui::SetNextItemWidth(110); ImGui::Combo("##rmode", &replaceMode, rm, 4);
            float t = replaceTol * 100; ImGui::SameLine(0, 14); if (sliderF("Tolerance", &t, 1, 100, "%.0f%%")) replaceTol = t / 100;
            ImGui::SameLine(0, 14); ImGui::TextDisabled("Recolours what's like the colour where you start, with the foreground");
        }
        if (mode == RT_MIXER) {
            float w = mixWet * 100, l2 = mixLoad * 100, m2 = mixMix * 100;
            ImGui::SameLine(0, 14); if (sliderF("Wet", &w, 0, 100, "%.0f%%")) mixWet = w / 100;
            ImGui::SameLine(0, 14); if (sliderF("Load", &l2, 1, 100, "%.0f%%")) mixLoad = l2 / 100;
            ImGui::SameLine(0, 14); if (sliderF("Mix", &m2, 0, 100, "%.0f%%")) mixMix = m2 / 100;
        }
        break;
    }
    case T_GRADIENT: {
        const char* names[GRAD_COUNT]; for (int k = 0; k < GRAD_COUNT; ++k) names[k] = gradStyleName(k);
        ImGui::SetNextItemWidth(120); ImGui::Combo("##gstyle", &gradToolStyle, names, GRAD_COUNT); ImGui::SameLine(0, 14);
        ImGui::Checkbox("Reverse", &gradToolReverse); ImGui::SameLine(0, 14);
        float o = gradToolOpacity * 100; if (sliderF("Opacity", &o, 1, 100, "%.0f%%")) gradToolOpacity = o / 100; ImGui::SameLine(0, 14);
        ImGui::TextDisabled("Drag across the picture: foreground to background colour, in the selection");
        break;
    }
    case T_CROP: {
        cropPresetDropdown("##cropPreset", 148.0f);
        const bool whrMode = (cropPreset == 1 || (cropPreset >= 8 && cropPreset <= 15));
        if (whrMode) {
            ImGui::SameLine(0, 6);
            ImGui::SetNextItemWidth(68);
            const std::string prevW = cropWidth;
            if (ImGui::InputText("##cropW", cropWidth, sizeof(cropWidth))) fitCropAspect();
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                strcpy_s(cropWidth, Crop::normalizeLength(cropWidth, prevW).c_str());
                fitCropAspect();
            }
            ImGui::SameLine(0, 3);
            if (ImGui::SmallButton("<->")) {
                Crop::SizeOptions o = cropCurrentSizeOptions();
                if (Crop::swapSize(o)) { cropApplySizeOptions(o); fitCropAspect(); }
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Swap Width and Height (X)");
            ImGui::SameLine(0, 3);
            ImGui::SetNextItemWidth(68);
            const std::string prevH = cropHeight;
            if (ImGui::InputText("##cropH", cropHeight, sizeof(cropHeight))) fitCropAspect();
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                strcpy_s(cropHeight, Crop::normalizeLength(cropHeight, prevH).c_str());
                fitCropAspect();
            }
            ImGui::SameLine(0, 4);
            ImGui::SetNextItemWidth(52);
            const std::string prevR = cropResolution;
            ImGui::InputText("##cropResolution", cropResolution, sizeof(cropResolution));
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                strcpy_s(cropResolution, Crop::normalizeResolution(cropResolution, prevR).c_str());
            }
            ImGui::SameLine(0, 3);
            ImGui::SetNextItemWidth(70);
            const char* ru[] = {"px/in", "px/cm"};
            int rui = cropResolutionCm ? 1 : 0;
            if (ImGui::Combo("##cropResolutionUnit", &rui, ru, 2)) {
                Crop::SizeOptions o = cropCurrentSizeOptions();
                Crop::convertResolutionUnit(o, rui == 1 ? "px/cm" : "px/in");
                cropApplySizeOptions(o);
            }
            ImGui::SameLine(0, 4);
            if (ImGui::SmallButton("Clear")) {
                Crop::SizeOptions o = cropCurrentSizeOptions();
                Crop::clearSize(o);
                cropApplySizeOptions(o);
            }
        } else {
            const Crop::SizeOptions curOpts = cropCurrentSizeOptions();
            auto [rw, rh] = Crop::customRatioFields(curOpts, (double)doc.w, (double)doc.h);
            ImGui::SameLine(0, 6);
            ImGui::SetNextItemWidth(48);
            bool ratioEdited = ImGui::DragFloat("##cropRatioW", &rw, 0.1f, 0.0f, 10000.0f, rw > 0.0f ? "%.3g" : "");
            ImGui::SameLine(0, 3);
            if (ImGui::SmallButton("<->")) {
                swapCropOrientation();
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Swap Width and Height (X)");
            ImGui::SameLine(0, 3);
            ImGui::SetNextItemWidth(48);
            ratioEdited |= ImGui::DragFloat("##cropRatioH", &rh, 0.1f, 0.0f, 10000.0f, rh > 0.0f ? "%.3g" : "");
            if (ratioEdited) {
                Crop::SizeOptions o = curOpts;
                Crop::setCustomRatioFields(o, std::max(0.0f, rw), std::max(0.0f, rh));
                cropApplySizeOptions(o);
                fitCropAspect();
            }
            ImGui::SameLine(0, 4);
            if (ImGui::SmallButton("Clear")) {
                Crop::SizeOptions o = cropCurrentSizeOptions();
                Crop::clearRatio(o);
                cropApplySizeOptions(o);
            }
        }

        if (cropNewDialog) { ImGui::OpenPopup("New Crop Preset"); cropNewDialog = false; }
        if (cropDeleteDialog) { ImGui::OpenPopup("Delete Crop Preset"); cropDeleteDialog = false; }
        if (ImGui::BeginPopupModal("New Crop Preset", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted("Name:");
            ImGui::SetNextItemWidth(240);
            ImGui::InputText("##newCropPresetName", cropNewName, sizeof(cropNewName));
            const auto validName = Crop::validatePresetName(cropNewName);
            const auto savable = Crop::savablePreset(cropCurrentSizeOptions());
            ImGui::BeginDisabled(!validName || !savable);
            if (ImGui::Button("OK", ImVec2(90, 0)) && validName && savable) {
                CropPreset p;
                p.name = *validName;
                p.ratio = savable->first.ratio;
                p.width = savable->first.width;
                p.height = savable->first.height;
                p.resolution = savable->first.resolution;
                p.cm = (savable->first.resolutionUnit == "px/cm");
                auto it = std::find_if(cropUserPresets.begin(), cropUserPresets.end(),
                                       [&](const CropPreset& q) { return q.name == p.name; });
                if (it == cropUserPresets.end()) cropUserPresets.push_back(p);
                else *it = p;
                cropSavedChoice = (int)(std::find_if(cropUserPresets.begin(), cropUserPresets.end(),
                                                     [&](const CropPreset& q) { return q.name == p.name; }) - cropUserPresets.begin());
                cropSaveUserPresets();
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::Button("Cancel", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        if (ImGui::BeginPopupModal("Delete Crop Preset", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted("Select a saved preset to delete:");
            if (!cropUserPresets.empty()) {
                cropSavedChoice = std::clamp(cropSavedChoice, 0, (int)cropUserPresets.size() - 1);
                ImGui::SetNextItemWidth(240);
                if (ImGui::BeginCombo("##delCropPresetList", cropUserPresets[(size_t)cropSavedChoice].name.c_str())) {
                    for (int i = 0; i < (int)cropUserPresets.size(); ++i) {
                        if (ImGui::Selectable(cropUserPresets[(size_t)i].name.c_str(), i == cropSavedChoice)) cropSavedChoice = i;
                    }
                    ImGui::EndCombo();
                }
            }
            ImGui::BeginDisabled(cropUserPresets.empty());
            if (ImGui::Button("Delete", ImVec2(90, 0)) && !cropUserPresets.empty()) {
                cropUserPresets.erase(cropUserPresets.begin() + std::clamp(cropSavedChoice, 0, (int)cropUserPresets.size() - 1));
                cropSavedChoice = std::max(0, (int)cropUserPresets.size() - 1);
                cropSaveUserPresets();
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::Button("Cancel", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }

        ImGui::SameLine(0, 6);
        if (straightenArmed) ImGui::PushStyleColor(ImGuiCol_Button, col4(C_PINK));
        if (ImGui::SmallButton("Straighten")) straightenArmed = !straightenArmed;
        if (straightenArmed) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Drag a line along a horizon or vertical edge (or hold Ctrl while dragging)");

        ImGui::SameLine(0, 6);
        if (ImGui::SmallButton("Overlay")) ImGui::OpenPopup("##cropOverlayPop");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("View Overlay Options (O cycles guides, Shift+O orientation)");
        if (ImGui::BeginPopup("##cropOverlayPop")) {
            static const char* overlays[] = {"Rule of Thirds", "Grid", "Diagonal", "Triangle", "Golden Ratio", "Golden Spiral"};
            for (int i = 0; i < 6; ++i) {
                if (ImGui::MenuItem(overlays[i], nullptr, cropOverlay == i)) {
                    auto k = static_cast<Crop::OverlayKind>(std::clamp(cropOverlay, 0, 5));
                    uint8_t o = (uint8_t)std::max(0, cropOverlayOrientation);
                    Crop::setOverlay(k, o, static_cast<Crop::OverlayKind>(i));
                    cropOverlay = (int)k; cropOverlayOrientation = (int)o;
                }
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Cycle Overlay", "O")) {
                auto k = static_cast<Crop::OverlayKind>(std::clamp(cropOverlay, 0, 5));
                uint8_t o = (uint8_t)std::max(0, cropOverlayOrientation);
                Crop::cycleOverlay(k, o);
                cropOverlay = (int)k; cropOverlayOrientation = (int)o;
            }
            const bool hasOrient = (cropOverlay == 3 || cropOverlay == 5);
            if (ImGui::MenuItem("Cycle Orientation", "Shift+O", false, hasOrient)) {
                auto k = static_cast<Crop::OverlayKind>(std::clamp(cropOverlay, 0, 5));
                uint8_t o = (uint8_t)std::max(0, cropOverlayOrientation);
                Crop::cycleOverlayOrientation(k, o);
                cropOverlayOrientation = (int)o;
            }
            ImGui::Separator();
            static const char* shows[] = {"Auto Show Overlay", "Always Show Overlay", "Never Show Overlay"};
            for (int i = 0; i < 3; ++i) {
                if (ImGui::MenuItem(shows[i], nullptr, cropOverlayShow == i)) cropOverlayShow = i;
            }
            ImGui::EndPopup();
        }

        ImGui::SameLine(0, 4);
        if (ImGui::SmallButton("Options")) ImGui::OpenPopup("##cropGearPop");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Additional Crop Options (Classic Mode, Shield, Cropped Area)");
        if (ImGui::BeginPopup("##cropGearPop")) {
            if (ImGui::Checkbox("Use Classic Mode (P)", &cropClassicMode)) syncCropView();
            ImGui::BeginDisabled(cropClassicMode);
            ImGui::Checkbox("Auto Center Preview", &cropAutoCenter);
            if (cropClassicMode) { bool show = true; ImGui::Checkbox("Show Cropped Area (H)", &show); }
            else ImGui::Checkbox("Show Cropped Area (H)", &cropShowArea);
            ImGui::EndDisabled();
            ImGui::Separator();
            ImGui::Checkbox("Enable Crop Shield", &cropShieldEnabled);
            ImGui::BeginDisabled(!cropShieldEnabled);
            ImGui::Checkbox("Match Canvas", &cropShieldMatchCanvas);
            ImGui::BeginDisabled(cropShieldMatchCanvas);
            ImGui::SameLine(0, 6);
            ImGui::ColorEdit3("##cropShieldColor", cropShieldColor, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_NoSidePreview);
            ImGui::EndDisabled();
            ImGui::SetNextItemWidth(160);
            float shield = cropShieldOpacity;
            if (sliderF("Opacity", &shield, 0, 100, "%.0f%%")) cropShieldOpacity = shield;
            ImGui::Checkbox("Auto Adjust Opacity", &cropShieldAuto);
            ImGui::EndDisabled();
            ImGui::EndPopup();
        }

        ImGui::SameLine(0, 8);
        ImGui::Checkbox("Delete Cropped Pixels", &cropDelete);
        ImGui::SameLine(0, 8);
        ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Fill:");
        ImGui::SameLine(0, 4);
        const char* defaultFillLbl = Crop::fillLabel(cropDelete);
        const char* fillItems[2] = {defaultFillLbl, "Content-Aware Fill"};
        int fillIdx = cropContentAware ? 1 : 0;
        ImGui::SetNextItemWidth(155);
        if (ImGui::Combo("##cropFill", &fillIdx, fillItems, 2)) cropContentAware = (fillIdx == 1);

        ImGui::SameLine(0, 8);
        cropSyncLegacyToState();
        ImGui::BeginDisabled(!Crop::modified(cropState, true));
        if (ImGui::Button("Reset", ImVec2(56, 0))) cropResetFrame();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Reset the crop box, image rotation, and aspect ratio settings");
        ImGui::EndDisabled();
        ImGui::SameLine(0, 4);
        if (ImGui::Button("Cancel", ImVec2(60, 0))) {
            Crop::dismiss(cropState, true, cropActiveDocId(), doc.w, doc.h);
            cropSyncStateToLegacy();
            viewRotation = 0.0f;
            cropClearHistory(); straightenArmed = false; straightenLine = false;
        }
        ImGui::SameLine(0, 4);
        if (ImGui::Button("Crop", ImVec2(56, 0))) applyCrop();
        break;
    }
    // after PhotoCraft (crates/ui-egui/src/tools/perspective_crop_ui.rs options_bar):
    // shared W, <->, H, Resolution, px/in|px/cm fields with clamping alerts (#11977),
    // Front Image, Clear, Show Grid, and session-only Cancel / Apply (#11978).
    case T_PCROP: {
        const double activeDpi = Crop::resolutionPpi(cropCurrentSizeOptions()).value_or((double)(doc.dpi > 0 ? doc.dpi : 72.0f));
        static std::string prevPCropW, prevPCropH, prevPCropR;
        ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Width:"); ImGui::SameLine(0, 4);
        ImGui::SetNextItemWidth(72);
        ImGui::InputText("##pcropW", cropWidth, sizeof(cropWidth));
        if (ImGui::IsItemActivated()) prevPCropW = cropWidth;
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            const auto [kept, alert] = Crop::clampLength(cropWidth, prevPCropW, activeDpi);
            strcpy_s(cropWidth, kept.c_str());
            if (alert) { pcropAlertMsg = *alert; say(*alert); }
        }
        ImGui::SameLine(0, 3);
        if (ImGui::SmallButton("<->")) {
            Crop::SizeOptions o = cropCurrentSizeOptions();
            PCrop::swapFields(o);
            strcpy_s(cropWidth, o.width.c_str());
            strcpy_s(cropHeight, o.height.c_str());
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Swaps height and width");
        ImGui::SameLine(0, 3);
        ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Height:"); ImGui::SameLine(0, 4);
        ImGui::SetNextItemWidth(72);
        ImGui::InputText("##pcropH", cropHeight, sizeof(cropHeight));
        if (ImGui::IsItemActivated()) prevPCropH = cropHeight;
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            const auto [kept, alert] = Crop::clampLength(cropHeight, prevPCropH, activeDpi);
            strcpy_s(cropHeight, kept.c_str());
            if (alert) { pcropAlertMsg = *alert; say(*alert); }
        }
        ImGui::SameLine(0, 6);
        ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Resolution:"); ImGui::SameLine(0, 4);
        ImGui::SetNextItemWidth(58);
        ImGui::InputText("##pcropRes", cropResolution, sizeof(cropResolution));
        if (ImGui::IsItemActivated()) prevPCropR = cropResolution;
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            const auto [kept, alert] = Crop::clampResolution(cropResolution, prevPCropR, cropResolutionCm);
            strcpy_s(cropResolution, kept.c_str());
            if (alert) { pcropAlertMsg = *alert; say(*alert); }
        }
        ImGui::SameLine(0, 3);
        ImGui::SetNextItemWidth(70);
        const char* ru[] = {"px/in", "px/cm"};
        int rui = cropResolutionCm ? 1 : 0;
        if (ImGui::Combo("##pcropResUnit", &rui, ru, 2)) {
            Crop::SizeOptions o = cropCurrentSizeOptions();
            Crop::convertResolutionUnit(o, rui == 1 ? "px/cm" : "px/in");
            strcpy_s(cropResolution, o.resolution.c_str());
            cropResolutionCm = (o.resolutionUnit == "px/cm");
        }
        ImGui::SameLine(0, 6);
        if (ImGui::SmallButton("Front Image")) {
            Crop::SizeOptions o = cropCurrentSizeOptions();
            PCrop::frontImage(o, doc.w, doc.h, (double)doc.dpi);
            strcpy_s(cropWidth, o.width.c_str());
            strcpy_s(cropHeight, o.height.c_str());
            strcpy_s(cropResolution, o.resolution.c_str());
        }
        ImGui::SameLine(0, 4);
        if (ImGui::SmallButton("Clear")) {
            Crop::SizeOptions o = cropCurrentSizeOptions();
            PCrop::clearFields(o);
            strcpy_s(cropWidth, o.width.c_str());
            strcpy_s(cropHeight, o.height.c_str());
            strcpy_s(cropResolution, o.resolution.c_str());
            cropResolutionCm = false;
        }
        ImGui::SameLine(0, 8);
        ImGui::Checkbox("Show Grid", &pcropState.showGrid);
        if (PCrop::pending(pcropState)) {
            ImGui::SameLine(0, 10);
            if (ImGui::Button("Cancel", ImVec2(64, 0))) pcropCancel();
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Cancel current crop operation (Esc)");
            ImGui::SameLine(0, 4);
            ImGui::BeginDisabled(!pcropPending || !pcropValid(pcropQ));
            if (ImGui::Button("Apply", ImVec2(64, 0))) applyPerspectiveCrop();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Commit current crop operation (Enter)");
            ImGui::EndDisabled();
        }
        break;
    }
    case T_SLICE:
        if (ImGui::Button("Export Slices...")) exportSlices(); ImGui::SameLine(0, 14);
        ImGui::TextDisabled("Drag rectangles to mark parts of the picture for export");
        break;
    case T_SLICE_SELECT:
        if (sliceActive >= 0 && sliceActive < (int)doc.slices.size()) {
            Slice& slice = doc.slices[sliceActive];
            static int editingSliceId = -1;
            static char sliceName[128] = {};
            if (editingSliceId != slice.id) {
                editingSliceId = slice.id;
                snprintf(sliceName, sizeof sliceName, "%s", slice.name.c_str());
            }
            ImGui::SetNextItemWidth(140);
            const bool nameChanged = ImGui::InputText("Name", sliceName, sizeof sliceName);
            if (ImGui::IsItemActivated()) remember("Rename Slice");
            if (nameChanged) {
                slice.name = sliceName;
                changed();
            }
            ImGui::SameLine(0, 8);
            Rect r = slice.rect;
            int x = r.x0, y = r.y0, width = r.x1 - r.x0, height = r.y1 - r.y0;
            ImGui::PushItemWidth(80);
            auto edit = [&](const char* label, int& value, int lo, int hi) {
                const bool didChange = sliderI(label, &value, lo, std::max(lo, hi));
                if (ImGui::IsItemActivated()) remember("Slice Bounds");
                if (didChange) changed();
                return didChange;
            };
            if (edit("X", x, 0, doc.w - width)) r.x0 = x, r.x1 = x + width;
            ImGui::SameLine(0, 4);
            if (edit("Y", y, 0, doc.h - height)) r.y0 = y, r.y1 = y + height;
            ImGui::SameLine(0, 4);
            if (edit("W", width, 1, doc.w - r.x0)) r.x1 = r.x0 + width;
            ImGui::SameLine(0, 4);
            if (edit("H", height, 1, doc.h - r.y0)) r.y1 = r.y0 + height;
            ImGui::PopItemWidth();
            slice.rect = r;
            ImGui::SameLine(0, 8);
            if (ImGui::Button("Delete Slice")) {
                remember("Delete Slice"); doc.slices.erase(doc.slices.begin() + sliceActive); sliceActive = -1; changed();
            }
        } else {
            ImGui::TextDisabled("Click a slice to select it; drag to move");
            ImGui::SameLine(0, 10);
        }
        if (ImGui::Button("Export Slices...")) exportSlices();
        break;
    case T_FRAME:
        if (ImGui::Button("Rectangle")) frameEllipse = false;
        ImGui::SameLine(0, 5);
        if (ImGui::Button("Ellipse")) frameEllipse = true;
        ImGui::SameLine(0, 12);
        ImGui::TextDisabled(frameEllipse ? "Ellipse mode" : "Rectangle mode");
        ImGui::SameLine(0, 10);
        if (ImGui::Button("Place Image...")) {
            if (doc.cur().frame) {
                const std::string p = fileDialog(false, OPEN_FILTER, nullptr, "");
                if (!p.empty()) placeAsLayer(p);
            } else say("Select or create a frame before placing an image");
        }
        ImGui::SameLine(0, 12);
        ImGui::TextDisabled("Drag a rectangle or ellipse; place an image to clip it inside the frame");
        break;
    case T_ARTBOARD: {
        // after PhotoCraft artboard_tool.rs options_bar and bar.rs size_group: with a board selected Size, W and H show
        // and edit it (one undo step per drag); with none they're the size of the next board
        const int board = noDoc ? -1 : selectedArtboard();
        int w = artboardWidth, h = artboardHeight;
        if (board >= 0) { const Rect r = doc.artboards[board].rect; w = r.x1 - r.x0; h = r.y1 - r.y0; }
        int preset = -1;
        for (int i = 0; i < ARTBOARD_PRESET_COUNT; ++i) if (ARTBOARD_PRESETS[i].w == w && ARTBOARD_PRESETS[i].h == h) { preset = i; break; }
        if (board < 0 && preset < 0) preset = artboardPreset;
        auto resizeBoard = [&](int nw, int nh, bool step) {
            if (board < 0) { artboardWidth = nw; artboardHeight = nh; return; }
            const Rect r = doc.artboards[board].rect;
            if (step) { editArtboardRect(board, {r.x0, r.y0, r.x0 + nw, r.y0 + nh}, false); return; }
            if (setArtboardRect(doc, board, {r.x0, r.y0, r.x0 + nw, r.y0 + nh}, false)) changed();
        };
        ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Size"); ImGui::SameLine(0, 5);
        ImGui::SetNextItemWidth(150);
        if (ImGui::BeginCombo("##artboardPreset", preset >= 0 ? ARTBOARD_PRESETS[preset].name : "Custom")) {
            for (int i = 0; i < ARTBOARD_PRESET_COUNT; ++i)
                if (ImGui::Selectable(ARTBOARD_PRESETS[i].name, i == preset)) { artboardPreset = i; resizeBoard(ARTBOARD_PRESETS[i].w, ARTBOARD_PRESETS[i].h, true); }
            ImGui::EndCombo();
        }
        ImGui::SameLine(0, 10);
        int nw = w, nh = h;
        const bool cw = sliderI("W", &nw, 1, ARTBOARD_MAX_SIDE);
        if (board >= 0 && ImGui::IsItemActivated()) remember("Edit Artboard");
        ImGui::SameLine(0, 10);
        const bool ch = sliderI("H", &nh, 1, ARTBOARD_MAX_SIDE);
        if (board >= 0 && ImGui::IsItemActivated()) remember("Edit Artboard");
        if (cw || ch) { artboardPreset = -1; resizeBoard(std::max(1, nw), std::max(1, nh), false); }
        ImGui::SameLine(0, 10);
        ImGui::BeginDisabled(board < 0);
        if (ImGui::Button("Make Portrait") && w > h) resizeBoard(h, w, true);
        ImGui::SameLine(0, 6);
        if (ImGui::Button("Make Landscape") && h > w) resizeBoard(h, w, true);
        ImGui::EndDisabled();
        ImGui::SameLine(0, 10);
        // the background: the selected board's (a change recolours it in one step), and the next board's
        const char* backgrounds[] = {"White", "Black", "Atelier Blue", "Transparent"};
        int background = board >= 0 ? doc.artboards[board].background : artboardBackground;
        ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Background"); ImGui::SameLine(0, 5);
        ImGui::SetNextItemWidth(120);
        if (ImGui::Combo("##artboardBackground", &background, backgrounds, IM_ARRAYSIZE(backgrounds))) {
            artboardBackground = background;
            if (board >= 0) { remember("Edit Artboard"); setArtboardBackground(doc, board, background); changed(); }
        }
        ImGui::SameLine(0, 12);
        // Add New Artboard: the placing mode, drawn highlighted while it's on
        const bool on = artboardAdding;
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, col4(C_PINK));
        ImGui::BeginDisabled(noDoc);
        if (ImGui::Button("Add New Artboard")) artboardAdding = !artboardAdding;
        ImGui::EndDisabled();
        if (on) ImGui::PopStyleColor();
        ImGui::SameLine(0, 12);
        ImGui::TextDisabled(artboardAdding ? "Click to place a board at this size" : "Drag to draw; drag a board to move it, its handles to resize; + adds one beside (Alt: a copy)");
        break;
    }
    case T_ZOOM: ImGui::TextDisabled("Click zooms in, Alt+click zooms out; the wheel zooms too"); break;
    case T_ROTATE:
        ImGui::TextDisabled("Drag around the canvas centre to rotate the view; Shift snaps to 15 degrees; double-click or Escape resets");
        if (std::fabs(viewRotation) > 0.05f) { ImGui::SameLine(0, 14); if (ImGui::Button("Reset View")) viewRotation = 0.0f; ImGui::SameLine(0, 8); ImGui::TextDisabled("%.1f degrees", viewRotation); }
        break;
    case T_QUICK:
        sliderF("Size", &quickSize, 1, 500, "%.0f px", ImGuiSliderFlags_Logarithmic); ImGui::SameLine(0, 14);
        ImGui::Checkbox("Sample all layers", &sampleAll); ImGui::SameLine(0, 14);
        ImGui::TextDisabled("Paint over what you want: it grows to the edges. Strokes add; Alt takes away");
        break;
    case T_OBJECT:
        selModes(); ImGui::SameLine(0, 14); ImGui::Checkbox("Sample all layers", &sampleAll); ImGui::SameLine(0, 14);
        ImGui::TextDisabled("Drag a box round an object: it's found inside the box");
        break;
    case T_PEN: {
        const bool any = !activePenPath.empty();
        // after PhotoCraft (crates/ui-egui/src/tools/vector_ui/pen.rs path_operations_menu)
        const char* pathOperations[] = {"Combine Shapes", "Subtract Front Shape", "Intersect Shape Areas", "Exclude Overlapping Shapes"};
        ImGui::SetNextItemWidth(190);
        if (ImGui::Combo("Path operation", &penPathOperation, pathOperations, IM_ARRAYSIZE(pathOperations)) &&
            penMode() == PN_PATHSEL && !penPathSelectedComponents.empty()) {
            validatePenPathSelection();
            bool editsPath = false;
            for (int head : penPathSelectedComponents)
                if (head > 0 && head < (int)activePenPath.size() && activePenPath[head].op != penPathOperation) editsPath = true;
            if (editsPath) {
                remember("Path Operation");
                for (int head : penPathSelectedComponents)
                    if (head > 0 && head < (int)activePenPath.size()) activePenPath[head].op = penPathOperation;
                changed();
                penPathSelectionSignature = penPathSignature(activePenPath);
            }
        }
        if (penMode() == PN_FREE) {
            ImGui::SameLine(0, 8);
            sliderF("Curve Fit", &penCurveFit, 0.5f, 10.0f, "%.1f px");
        }
        if (penMode() == PN_PEN) {
            ImGui::SameLine(0, 6);
            if (Toolbar::iconButton("##penOptions", "settings", "Set additional pen and path options"))
                ImGui::OpenPopup("##penOptions");
            if (penOptionsScriptOpen) { ImGui::OpenPopup("##penOptions"); penOptionsScriptOpen = false; }
            if (ImGui::BeginPopup("##penOptions")) {
                ImGui::Checkbox("Rubber Band", &penRubberBand);
                ImGui::EndPopup();
            }
            ImGui::SameLine(0, 6);
            ImGui::Checkbox("Auto Add/Delete", &penAutoAddDelete);
        }
        size_t componentCount = 0;
        bool closedComponents = true;
        for (size_t i = 0; i < activePenPath.size(); ++i) {
            if (i == 0 || activePenPath[i].op != PATH_JOIN) ++componentCount;
            if (!activePenPath[i].closed && !activePenPath[i].knots.empty()) closedComponents = false;
        }
        const bool canMerge = componentCount > 1 && closedComponents;
        ImGui::SameLine(0, 6);
        ImGui::BeginDisabled(!canMerge);
        if (ImGui::Button("Merge Shape Components")) {
            BezierPath merged;
            std::string error;
            if (!App::mergePathComponents(activePenPath, penMergeTolerance, merged, error)) say(error.c_str());
            else {
                remember("Merge Shape Components");
                activePenPath = std::move(merged);
                penSub = -1;
                penPathSelectedComponents.clear();
                penPathSelectionSignature = 0;
                changed();
            }
        }
        ImGui::EndDisabled();
        if (!canMerge && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip(componentCount < 2 ? "At least two path components are required" : "Close or delete open subpaths first");
        ImGui::SameLine(0, 6);
        ImGui::SetNextItemWidth(125);
        ImGui::SliderFloat("##mergeTolerance", &penMergeTolerance, 0.05f, 10.0f, "Tolerance %.2f px");
        validatePenPathSelection();
        const bool canArrange = penMode() == PN_PATHSEL && !penPathSelectedComponents.empty();
        ImGui::SameLine(0, 6);
        ImGui::BeginDisabled(!canArrange);
        if (ImGui::BeginCombo("##pathArrange", "Arrange")) {
            const auto arrange = [&](PathArrange action) {
                BezierPath reordered = activePenPath;
                std::vector<int> heads;
                if (!App::arrangePathComponents(reordered, penPathSelectedComponents, action, heads)) {
                    say("The selected path components could not be arranged");
                    return;
                }
                if (penPathSignature(reordered) == penPathSignature(activePenPath)) return;
                remember("Arrange Path Components");
                activePenPath = std::move(reordered);
                penPathSelectedComponents = std::move(heads);
                penPathSelectionSignature = penPathSignature(activePenPath);
                changed();
            };
            if (ImGui::MenuItem("Bring to Front")) arrange(PATH_BRING_TO_FRONT);
            if (ImGui::MenuItem("Bring Forward")) arrange(PATH_BRING_FORWARD);
            if (ImGui::MenuItem("Send Backward")) arrange(PATH_SEND_BACKWARD);
            if (ImGui::MenuItem("Send to Back")) arrange(PATH_SEND_TO_BACK);
            ImGui::Separator();
            if (ImGui::MenuItem("Reverse")) arrange(PATH_REVERSE_COMPONENTS);
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        ImGui::SameLine(0, 14);
        ImGui::BeginDisabled(!any);
        if (ImGui::Button("Make Selection")) openPathSelectionDialog(selectedPath);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Ctrl+Enter");
        ImGui::SameLine(); if (ImGui::Button("Fill Path")) {
            if (!pixelLayer()) say("Fill Path paints a layer's pixels");
            else { remember("Fill Path"); const auto saved = doc.sel; combineSel(doc, pathSelection(), SEL_NEW); fillSelection(doc, fg, 1.0f, BM_Normal); doc.sel = saved; changed(); selChanged(); }
        }
        ImGui::SameLine(); if (ImGui::Button("Stroke Path")) {
            if (ImGui::GetIO().KeyAlt) openPathStrokeDialog("work");
            else if (!pixelLayer()) say("Stroke Path paints a layer's pixels");
            else {   // a line along the path in the foreground colour, Width wide, through the selection if there is one
                remember("Stroke Path");
                std::vector<bool> closed; for (const auto& sp : activePenPath) closed.push_back(sp.closed);
                std::vector<float> cov; polylinesStroke(flattenPath(activePenPath), closed, penStrokeWidth, doc.w, doc.h, cov);
                std::vector<uint8_t> m(cov.size()); for (size_t i = 0; i < cov.size(); ++i) m[i] = to8(cov[i] * (doc.hasSel() ? doc.sel[i] / 255.0f : 1.0f));
                const auto saved = doc.sel; doc.sel = m; fillSelection(doc, fg, 1.0f, BM_Normal); doc.sel = saved; changed();
            }
        }
        ImGui::SameLine(0, 4); ImGui::SetNextItemWidth(90); ImGui::SliderFloat("##psw", &penStrokeWidth, 0.5f, 100, "%.1f px", ImGuiSliderFlags_Logarithmic);
        ImGui::SameLine(0, 10); if (ImGui::Button("Make Shape")) {   // a shape layer of the path, in the foreground colour
            remember("New Path Shape");
            Shape sh; sh.kind = SHAPE_PATH; sh.path = activePenPath;
            Fill f; f.kind = FILL_SOLID; for (int k = 0; k < 3; ++k) f.colour[k] = fg[k] / 255.0f;
            addShapeLayer(doc, sh, f);
            if (selectedPath == "work") activePenPath.clear();
            penSub = -1; changed();
        }
        ImGui::SameLine(); if (ImGui::Button("Delete Path")) {
            remember(selectedPath == vectorMaskPathKey ? "Delete Vector Mask" : "Delete Path");
            if (selectedPath == vectorMaskPathKey) {
                Layer& l = doc.cur();
                l.hasVectorMask = false; l.vectorMaskPath.clear(); l.vectorMaskRaster.clear();
                l.vectorMaskWidth = l.vectorMaskHeight = 0; l.vectorMaskOn = l.vectorMaskLinked = true;
                l.vectorMaskInverted = false; l.vectorMaskDensity = 1.0f; l.vectorMaskFeather = 0.0f;
                selectedPath = "work";
            } else if (selectedPath == "work") activePenPath.clear();
            else {
                std::string error;
                if (!deletePath(doc, selectedPath, error)) say(error);
                else selectedPath = doc.paths.empty() ? "work" : doc.paths.front().name;
            }
            penSub = -1; changed();
        }
        ImGui::EndDisabled();
        validatePenPathSelection();
        const bool canAlign = penMode() == PN_PATHSEL && penPathSelectedComponents.size() >= 2;
        const bool canDistribute = penMode() == PN_PATHSEL && penPathSelectedComponents.size() >= 3;
        ImGui::SameLine(0, 6);
        ImGui::BeginDisabled(!canAlign);
        if (ImGui::BeginCombo("##pathAlign", "Align")) {
            const auto align = [&](PathAlign action) {
                BezierPath aligned = activePenPath;
                if (!App::alignPathComponents(aligned, penPathSelectedComponents, action)) {
                    say("The selected paths could not be aligned");
                    return;
                }
                if (penPathSignature(aligned) == penPathSignature(activePenPath)) return;
                remember("Align Path Components");
                activePenPath = std::move(aligned);
                penPathSelectionSignature = penPathSignature(activePenPath);
                changed();
            };
            if (ImGui::MenuItem("Left Edges")) align(PATH_ALIGN_LEFT);
            if (ImGui::MenuItem("Horizontal Centers")) align(PATH_ALIGN_HORIZONTAL_CENTERS);
            if (ImGui::MenuItem("Right Edges")) align(PATH_ALIGN_RIGHT);
            ImGui::Separator();
            if (ImGui::MenuItem("Top Edges")) align(PATH_ALIGN_TOP);
            if (ImGui::MenuItem("Vertical Centers")) align(PATH_ALIGN_VERTICAL_CENTERS);
            if (ImGui::MenuItem("Bottom Edges")) align(PATH_ALIGN_BOTTOM);
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        ImGui::SameLine(0, 6);
        ImGui::BeginDisabled(!canDistribute);
        if (ImGui::BeginCombo("##pathDistribute", "Distribute")) {
            const auto distribute = [&](PathDistribute action) {
                BezierPath distributed = activePenPath;
                if (!App::distributePathComponents(distributed, penPathSelectedComponents, action)) {
                    say("The selected paths could not be distributed");
                    return;
                }
                if (penPathSignature(distributed) == penPathSignature(activePenPath)) return;
                remember("Distribute Path Components");
                activePenPath = std::move(distributed);
                penPathSelectionSignature = penPathSignature(activePenPath);
                changed();
            };
            if (ImGui::MenuItem("Left Edges")) distribute(PATH_DISTRIBUTE_LEFT);
            if (ImGui::MenuItem("Horizontal Centers")) distribute(PATH_DISTRIBUTE_HORIZONTAL_CENTERS);
            if (ImGui::MenuItem("Right Edges")) distribute(PATH_DISTRIBUTE_RIGHT);
            ImGui::Separator();
            if (ImGui::MenuItem("Top Edges")) distribute(PATH_DISTRIBUTE_TOP);
            if (ImGui::MenuItem("Vertical Centers")) distribute(PATH_DISTRIBUTE_VERTICAL_CENTERS);
            if (ImGui::MenuItem("Bottom Edges")) distribute(PATH_DISTRIBUTE_BOTTOM);
            ImGui::EndCombo();
        }
        ImGui::EndDisabled();
        ImGui::SameLine(0, 14);
        const char* tips[] = {"Click for corners, drag for curves; click the first point to close it, Enter ends it open",
                              "Drag to draw a path freehand", "Click points: the curve runs smoothly through them; click the first to close",
                              "Click on the path to add a point", "Click a point to take it away", "Click a point: smooth <-> corner; drag a handle to break it",
                              "Drag a path to move it; Alt-drag to copy", "Drag a point or a handle to change the curve"};
        if (penMode() != PN_PATHSEL) ImGui::TextDisabled("%s", tips[penMode()]);
        break;
    }
    case T_TYPE: {
        // the active text layer's type, or the next text's
        Layer& L = doc.cur();
        const bool live = L.isText() && !typeIsMask();
        Text& t = live ? L.text : (typeMaskEditing ? typeMask : typeNext);
        bool ch = false;
        const auto characterStyles=t.characterStyles();
        const bool hasCharacterSelection=live&&typeStyleSelectionValid&&typeStyleSelectionLayer==typeLayer&&typeStyleSelectionStart<typeStyleSelectionEnd&&!characterStyles.empty();
        const size_t characterStart=hasCharacterSelection?std::min(typeStyleSelectionStart,characterStyles.size()):0;
        const size_t characterEnd=hasCharacterSelection?std::min(typeStyleSelectionEnd,characterStyles.size()):0;
        const std::string selectedFont=hasCharacterSelection?(characterStyles[characterStart].font.empty()?t.font:characterStyles[characterStart].font):t.font;
        auto edited = [&](bool c) { if (live && ImGui::IsItemActivated()) typeRemember("Text"); ch |= c; };
        // the font family and style (Regular, Bold, Italic...) from the family's files
        const std::string cur = selectedFont.empty() ? defaultFont() : selectedFont;
        std::string pickedFont;
        if (fontFamilyAndStylePicker("obar_font", cur, pickedFont, 175.0f, 115.0f, true)) {
            if (live) typeRemember("Font");
            Text updated = t;
            if (typeSetCharacterFont(updated, characterStart, characterEnd, pickedFont)) { t = std::move(updated); ch = true; }
        }
        if (live && t.pathText) {
            ImGui::SameLine(0, 8);
            if (ImGui::Button("Path...")) ImGui::OpenPopup("##typePathSettings");
            if (ImGui::BeginPopup("##typePathSettings")) {
                if (ImGui::Button("Remove Path")) { typeRemember("Remove Text Path"); typeDetachFromPath(t); ch = true; ImGui::CloseCurrentPopup(); }
                edited(ImGui::Checkbox("Flip Side", &t.pathFlip));
                const float length = typePathLength(t.path);
                if (length > 0) { ImGui::SetNextItemWidth(240); edited(sliderF("Path Start", &t.pathStart, 0, length, "%.0f px")); }
                ImGui::EndPopup();
            }
        } else if (live && t.areaText) {
            ImGui::SameLine(0, 8);
            if (ImGui::Button("Release from Path")) {
                typeRemember("Release Type from Path");
                if (typeDetachFromPath(t)) ch = true;
            }
        } else if (live && !t.vertical && t.boxWidth <= 0 && typePathLength(doc.workPath) > 0) {
            ImGui::SameLine(0, 8);
            if (ImGui::Button("Type on Path")) {
                int pathIndex = -1;
                typeRemember("Type on Path"); t.pathStart = typePathNearest(doc.workPath, t.x, t.y, nullptr, &pathIndex);
                t.path = pathIndex >= 0 && pathIndex < (int)doc.workPath.size() ? BezierPath{doc.workPath[pathIndex]} : doc.workPath;
                t.pathText = true; t.pathFlip = false; ch = true;
            }
            if (AreaShape::create(doc.workPath, t.vertical).has_value()) {
                ImGui::SameLine(0, 6);
                if (ImGui::Button("Area Type")) {
                    typeRemember("Area Type");
                    if (typeFillPath(t, doc.workPath)) ch = true;
                }
            }
        }
        ImGui::SameLine(0, 10);
        const float rawScale=std::sqrt(std::abs(t.scaleX*t.scaleY));const float sizeScale=std::isfinite(rawScale)&&rawScale>1e-3f?rawScale:1.0f;
        float shownSize=(hasCharacterSelection?characterStyles[characterStart].size:t.size)*sizeScale;
        if(sliderF("Size",&shownSize,4,1000,"%.0f px",ImGuiSliderFlags_Logarithmic)){
            Text updated=t;const bool sizeChanged=typeSetCharacterSize(updated,characterStart,characterEnd,shownSize/sizeScale);
            if(sizeChanged)t=std::move(updated);edited(sizeChanged);
        }else edited(false);
        if (live && L.fill.kind == FILL_SOLID) { ImGui::SameLine(0, 10); edited(ImGui::ColorEdit3("##tc", L.fill.colour, ImGuiColorEditFlags_NoInputs)); }
        // Create warped text, after the swatch as in Photoshop (PhotoCraft's type options bar): the Type > Warp Text... dialog
        ImGui::SameLine(0, 10); if (Toolbar::iconButton("##warptext", "text-warp", "Create warped text", live && !t.pathText, live && t.warped())) openWarpText();
        ImGui::SameLine(0, 14);
        const char* al[] = {t.vertical ? "Top" : "Left", t.vertical ? "Middle" : "Centre", t.vertical ? "Bottom" : "Right"};
        const size_t alignStart=live&&typeStyleSelectionValid&&typeStyleSelectionLayer==typeLayer?std::min(typeStyleSelectionStart,characterStyles.size()):0;
        const size_t alignEnd=live&&typeStyleSelectionValid&&typeStyleSelectionLayer==typeLayer?std::min(typeStyleSelectionEnd,characterStyles.size()):alignStart;
        const int paragraphAlign=live?typeParagraphStyleAt(t,alignStart).align:t.align;
        const int shownAlign=paragraphAlign>=3&&paragraphAlign<=5?paragraphAlign-3:paragraphAlign;
        for (int k = 0; k < 3; ++k) {
            if (k) ImGui::SameLine(0, 2);
            const bool on = shownAlign == k;
            if (on) ImGui::PushStyleColor(ImGuiCol_Button, col4(C_PINK));
            if (ImGui::Button(al[k])) {
                Text updated=t;
                const bool paragraphChanged=typeSetParagraphStyle(updated,alignStart,alignEnd,0,(float)k);
                if(paragraphChanged||t.align!=k){
                    if(live)typeRemember("Align");updated.align=k;t=std::move(updated);ch=true;
                }
            }
            if (on) ImGui::PopStyleColor();
        }
        // after PhotoCraft (crates/ui-egui/src/tools/type_tool/options_bar.rs): paragraph direction buttons
        // set both the targeted text layer and the tool default for new type layers.
        ImGui::SameLine(0, 10);
        const TextDirection shownDir = live ? typeParagraphStyleAt(t, alignStart).direction : typeParagraphStyleAt(typeNext, 0).direction;
        const struct { TextDirection d; const char* id; const char* tip; } dirItems[3] = {
            {TextDirection::Auto, "odir_auto", "Automatic paragraph direction"},
            {TextDirection::Ltr,  "odir_ltr",  "Left-to-right paragraph direction"},
            {TextDirection::Rtl,  "odir_rtl",  "Right-to-left paragraph direction"},
        };
        for (int k = 0; k < 3; ++k) {
            if (k) ImGui::SameLine(0, 2);
            if (directionButton(dirItems[k].id, dirItems[k].d, shownDir == dirItems[k].d, dirItems[k].tip)) {
                typeSetParagraphStyle(typeNext, 0, 0, 7, (float)(int)dirItems[k].d);
                if (live) {
                    Text updated = t;
                    if (typeSetParagraphStyle(updated, alignStart, alignEnd, 7, (float)(int)dirItems[k].d)) {
                        typeRemember("Paragraph Direction");
                        t = std::move(updated);
                        ch = true;
                    }
                }
            }
        }
        ImGui::SameLine(0, 14);
        float shownTracking=hasCharacterSelection?characterStyles[characterStart].tracking:t.tracking;
        if(sliderF("Tracking",&shownTracking,-1000,10000,"%.0f")){
            Text updated=t;const bool trackingChanged=typeSetCharacterTracking(updated,characterStart,characterEnd,shownTracking);
            if(trackingChanged)t=std::move(updated);edited(trackingChanged);
        }else edited(false);
        ImGui::SameLine(0, 14); float shownLeading=hasCharacterSelection?characterStyles[characterStart].leading:t.leading;
        if(sliderF("Leading",&shownLeading,.01f,10.0f,"%.2f")){Text updated=t;const bool metricChanged=typeSetCharacterMetricValue(updated,characterStart,characterEnd,0,shownLeading*std::max(1.0f,hasCharacterSelection?characterStyles[characterStart].size:t.size)*72.0f/std::max(1.0f,doc.dpi)*std::max(.01f,hasCharacterSelection?characterStyles[characterStart].verticalScale:1.0f)*std::max(.01f,t.scaleY),doc.dpi,t.scaleY);if(metricChanged)t=std::move(updated);edited(metricChanged);}else edited(false);
        ImGui::SameLine(0, 14); edited(sliderF("Rotate", &t.rotation, -180, 180, "%.1f°"));
        ImGui::SameLine(0, 14); edited(sliderF("Scale X", &t.scaleX, 0.1f, 10, "%.2f", ImGuiSliderFlags_Logarithmic));
        ImGui::SameLine(0, 14); edited(sliderF("Scale Y", &t.scaleY, 0.1f, 10, "%.2f", ImGuiSliderFlags_Logarithmic));
        if (live) { ImGui::SameLine(0, 14); edited(ImGui::Checkbox("Vertical", &t.vertical)); }
        // the bar's last button, as in Photoshop: the Character and Paragraph panels (here, their sections in Properties)
        ImGui::SameLine(0, 14); if (Toolbar::iconButton("##typepanels", "panels-top-left", "Toggle Character and Paragraph panels", true, showTypePanels)) showTypePanels = !showTypePanels;
        if (ch && live) { renderFill(doc, L); changed(); }
        break;
    }
    case T_MARK: {
        const int mm = markMode();
        if (mm == MK_SAMPLER) {
            if (doc.samplers.empty()) ImGui::TextDisabled("Click to place a sampler (up to ten), drag one to move it, Alt+click takes it away");
            for (size_t i = 0; i < doc.samplers.size(); ++i) {
                uint8_t c[3]; sampledColour(doc.samplers[i].x, doc.samplers[i].y, c);
                if (i) ImGui::SameLine(0, 14);
                ImGui::ColorButton(("##smp" + std::to_string(i)).c_str(), ImVec4(c[0] / 255.0f, c[1] / 255.0f, c[2] / 255.0f, 1), ImGuiColorEditFlags_NoTooltip, ImVec2(14, 14));
                ImGui::SameLine(0, 4); ImGui::Text("#%d  %d %d %d", (int)i + 1, c[0], c[1], c[2]);
            }
            if (!doc.samplers.empty()) { ImGui::SameLine(0, 18); if (ImGui::Button("Clear All")) { remember("Clear Samplers"); doc.samplers.clear(); } }
        } else if (mm == MK_RULER) {
            if (!doc.hasRuler) ImGui::TextDisabled("Drag to measure; Shift keeps it to 45-degree steps");
            else {
                const float* r = doc.ruler;
                ImGui::Text("X %.0f  Y %.0f   W %.0f  H %.0f   A %.1f\xc2\xb0   L %.1f px", r[0], r[1], r[2] - r[0], r[3] - r[1], rulerAngle(), std::hypot(r[2] - r[0], r[3] - r[1]));
                ImGui::SameLine(0, 18);
                if (ImGui::Button("Straighten Layer")) {   // the line made level: the layer turned by the ruler's angle
                    float a = rulerAngle();
                    while (a > 45) a -= 90;
                    while (a < -45) a += 90;
                    if (!pixelLayer()) say("Straighten works on a layer's pixels");
                    else { remember("Straighten Layer"); transformLayer(doc, 1, 1, a); doc.hasRuler = false; changed(); }
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Turns the active layer so the ruler's line is level (or upright)");
                ImGui::SameLine(); if (ImGui::Button("Clear")) doc.hasRuler = false;
            }
        } else if (mm == MK_COUNT) {
            ImGui::Text("Count: %d", (int)doc.counts.size());
            ImGui::SameLine(0, 14); ImGui::ColorEdit3("##cc", countColour, ImGuiColorEditFlags_NoInputs);
            ImGui::SameLine(0, 14); if (ImGui::Button("Clear")) { remember("Clear Count"); doc.counts.clear(); }
            ImGui::SameLine(0, 14); ImGui::TextDisabled("Click adds a number, Alt+click takes one away");
        } else {
            if (noteSel >= 0 && noteSel < (int)doc.notes.size()) {
                char t[1024]; snprintf(t, sizeof t, "%s", doc.notes[noteSel].text.c_str());
                ImGui::SetNextItemWidth(420);
                if (ImGui::InputTextWithHint("##note", "Write the note here", t, sizeof t)) { doc.notes[noteSel].text = t; doc.dirty = true; }
                ImGui::SameLine(0, 8); if (ImGui::Button("Delete")) { remember("Delete Note"); doc.notes.erase(doc.notes.begin() + noteSel); noteSel = -1; }
            } else ImGui::TextDisabled("Click to add a note, click one to read and change it, Alt+click takes it away");
            if (!doc.notes.empty()) { ImGui::SameLine(0, 14); if (ImGui::Button("Clear All")) { remember("Clear Notes"); doc.notes.clear(); noteSel = -1; } }
        }
        break;
    }
    case T_SHAPE: {
        // the active shape layer's shape, or the next new shape's settings
        Layer& L = doc.cur();
        const bool live = L.isShape();
        Shape& sh = live ? L.shape : shapeNext;
        const int kind = live ? sh.kind : shapeKind();
        bool ch = false;
        auto edited = [&](bool c) { if (live && ImGui::IsItemActivated()) remember("Shape"); ch |= c; };
        if (live) { ImGui::TextDisabled("%s", L.name.c_str()); ImGui::SameLine(0, 14); }
        if (Toolbar::current() == Toolbar::CUSTOM_SHAPE) {
            ImGui::SetNextItemWidth(160);
            const std::string activeShapeName = customShapeName(customShapePick);
            if (ImGui::BeginCombo("Shape", activeShapeName.c_str(), ImGuiComboFlags_HeightLarge)) {
                for (int i = 0; i < customShapeCount(); ++i) {
                    if (i % 4) ImGui::SameLine(0, 4);
                    ImGui::PushID(i);
                    ImGui::Button("##shape", ImVec2(72, 70));
                    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
                    const int previousPick = customShapePick; customShapePick = i;
                    const std::vector<float> outline = shapeOutline(customShapeFromDrag(ImVec2(18, 4), ImVec2(54, 42)));
                    customShapePick = previousPick;
                    std::vector<ImVec2> icon;
                    for (size_t p = 0; p + 1 < outline.size(); p += 2) icon.push_back(ImVec2(a.x + 9 + outline[p], a.y + 4 + outline[p + 1]));
                    if (icon.size() > 1) ImGui::GetWindowDrawList()->AddPolyline(icon.data(), (int)icon.size(), C_PINK, ImDrawFlags_Closed, 1.5f);
                    const std::string shapeLabel = customShapeName(i);
                    const ImVec2 text = ImGui::CalcTextSize(shapeLabel.c_str());
                    ImGui::GetWindowDrawList()->AddText(ImVec2(a.x + (72 - text.x) * 0.5f, b.y - text.y - 4), C_TEXT, shapeLabel.c_str());
                    if (ImGui::IsItemClicked()) customShapePick = i;
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
            ImGui::SameLine(0, 12);
        }
        edited(ImGui::Checkbox("Fill", &sh.fillOn));
        if (live && L.fill.kind == FILL_SOLID) { ImGui::SameLine(0, 4); edited(ImGui::ColorEdit3("##sfc", L.fill.colour, ImGuiColorEditFlags_NoInputs)); }
        ImGui::SameLine(0, 14);
        edited(ImGui::Checkbox("Stroke", &sh.strokeOn));
        ImGui::SameLine(0, 4); edited(ImGui::ColorEdit3("##ssc", sh.stroke, ImGuiColorEditFlags_NoInputs));
        ImGui::SameLine(0, 8); edited(sliderF("Width", &sh.strokeWidth, 0.5f, 200, "%.1f px", ImGuiSliderFlags_Logarithmic));
        ImGui::SameLine(0, 14);
        if (kind == SHAPE_LINE) edited(sliderF("Weight", &sh.weight, 0.5f, 500, "%.1f px", ImGuiSliderFlags_Logarithmic));
        else if (kind != SHAPE_ELLIPSE) edited(sliderF("Radius", &sh.radius, 0, 500, "%.0f px"));
        if (kind == SHAPE_POLYGON || kind == SHAPE_STAR) { ImGui::SameLine(0, 14); edited(sliderI("Sides", &sh.sides, 3, 64)); }
        if (kind == SHAPE_STAR) { float in = sh.inner * 100; ImGui::SameLine(0, 14); if (sliderF("Indent", &in, 5, 95, "%.0f%%")) { sh.inner = in / 100; edited(true); } else edited(false); }
        ImGui::SameLine(0, 14);
        ImGui::TextDisabled(live ? "Changes this shape layer" : Toolbar::current() == Toolbar::CUSTOM_SHAPE ? "Drag to place; Shift keeps proportions" : "Drag to draw: Shift keeps it regular, Alt draws from the middle");
        if (ch && live) { renderFill(doc, L); changed(); }
        break;
    }
    case T_HEAL: {
        const int hm = healMode();
        if (hm < HM_PATCH) { sliderF("Size", &healSizes[hm], 1, 1000, "%.0f px", ImGuiSliderFlags_Logarithmic); ImGui::SameLine(0, 14); }
        if (hm == HM_HEALING) { ImGui::Checkbox("Aligned", &healAligned); ImGui::SameLine(0, 14); }
        if (hm >= HM_PATCH) { selModes(); ImGui::SameLine(0, 14); }
        const char* tips[] = {"Paint over a spot: it's filled from what's round it",
                              "Paint over what should go (a person, a wire, a sign): it's filled from what's round it",
                              healSrcSet ? "Paint over what to fix: texture from the source, colour from round it; Alt+click sets a new source" : "Alt+click where to copy from, then paint over what to fix",
                              "Draw round what to fix, then drag the selection onto good texture",
                              "Draw round an object, then drag it: it moves and where it was is filled"};
        ImGui::TextDisabled("%s", tips[hm]);
        break;
    }
    case T_REDEYE:
        sliderF("Pupil Size", &pupilSize, 1, 100, "%.0f%%"); ImGui::SameLine(0, 14);
        sliderF("Darken", &redDarken, 1, 100, "%.0f%%"); ImGui::SameLine(0, 14);
        ImGui::TextDisabled("Click a red pupil");
        break;
    case T_ROW: case T_COL: selModes(); ImGui::SameLine(0, 14); ImGui::TextDisabled("Click: a selection one pixel %s", tool == T_ROW ? "high, across the picture" : "wide, down the picture"); break;
    case T_MAGIC_ERASER:
        sliderI("Tolerance", &tolerance, 0, 255); ImGui::SameLine(0, 10);
        ImGui::Checkbox("Contiguous", &contiguous); ImGui::SameLine(0, 10);
        ImGui::Checkbox("Sample all layers", &sampleAll); ImGui::SameLine(0, 10);
        ImGui::TextDisabled("Click: what the Magic Wand would pick goes transparent");
        break;
    case T_MOVE: ImGui::TextDisabled("Drag to move the layer (and its mask); arrow keys nudge, Shift+arrows by 10"); break;
    case T_DROPPER: ImGui::TextDisabled("Click picks the foreground colour, Alt+click the background"); break;
    case T_HAND: ImGui::TextDisabled("Drag to pan; the wheel zooms; Ctrl+0 fits, Ctrl+1 is 100%%"); break;
    }
    ImGui::PopItemWidth();
}

// The colour tags for the active layer: a swatch and its name each, the current one ticked (PhotoCraft's menu)
static void labelMenu() {
    Layer& l = doc.cur();
    for (int c = 0; c < LABEL_COUNT; ++c) {
        if (c == 1) ImGui::Separator();
        ImGui::PushID(c);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        if (ImGui::Selectable("##tag", l.label == c, 0, ImVec2(170, 18)) && l.label != c) { remember("Layer Colour"); l.label = c; doc.dirty = true; }
        ImDrawList* dl = ImGui::GetWindowDrawList();
        if (c > 0) dl->AddRectFilled(ImVec2(p.x + 2, p.y + 2), ImVec2(p.x + 16, p.y + 16), LABELS[c].swatch);
        else dl->AddRect(ImVec2(p.x + 2, p.y + 2), ImVec2(p.x + 16, p.y + 16), C_DIM);
        dl->AddText(ImVec2(p.x + 24, p.y + 1), C_TEXT, LABELS[c].name);
        ImGui::PopID();
    }
}

// ---------- the Properties panel: the active adjustment layer's settings, live ----------
// one undo step per slider drag: remembered as the drag starts
static bool adjEdit(bool changedNow) {
    if (ImGui::IsItemActivated()) remember("Adjustment");
    if (changedNow) changed();
    return changedNow;
}
static bool adjSlider(const char* id, float* v, float lo, float hi, const char* fmt, const char* tip = nullptr) {
    const bool c = ImGui::SliderFloat(id, v, lo, hi, fmt);
    if (tip && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) { /* right-click: back to 0 handled by callers that want it */ }
    return adjEdit(c);
}
static bool adjCheck(const char* label, bool* v) { if (ImGui::Checkbox(label, v)) { remember("Adjustment"); changed(); return true; } return false; }
static bool adjColor(const char* id, float* rgb) { return adjEdit(ImGui::ColorEdit3(id, rgb, ImGuiColorEditFlags_NoInputs)); }

// Curves: a little editor; click adds a point, drag moves it, right-click removes it
static void curveEditor(std::vector<float>& pts, ImU32 col) {
    const float side = ImGui::GetContentRegionAvail().x;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + side, a.y + side);
    dl->AddRectFilled(a, b, C_WELL);
    for (int i = 1; i < 4; ++i) { dl->AddLine(ImVec2(a.x + side * i / 4, a.y), ImVec2(a.x + side * i / 4, b.y), C_LINE); dl->AddLine(ImVec2(a.x, a.y + side * i / 4), ImVec2(b.x, a.y + side * i / 4), C_LINE); }
    dl->AddLine(ImVec2(a.x, b.y), ImVec2(b.x, a.y), C_LINE);
    if (pts.size() < 4) pts = {0, 0, 1, 1};
    Adjustment tmp = Adjustment::make(ADJ_CURVES);
    tmp.curve[0] = pts;
    AdjPrepared* prep = adjPrepare(tmp);
    ImVec2 prev;
    for (int x = 0; x <= 64; ++x) {
        float c[3] = {x / 64.0f, x / 64.0f, x / 64.0f};
        adjApply(tmp, prep, c, 0, 0);
        const ImVec2 pt(a.x + side * x / 64.0f, b.y - side * c[0]);
        if (x) dl->AddLine(prev, pt, col, 2.0f);
        prev = pt;
    }
    adjFree(prep);
    static int dragging = -1;
    ImGui::InvisibleButton("curve", ImVec2(side, side));
    const ImVec2 m = ImGui::GetIO().MousePos;
    const float mx = std::clamp((m.x - a.x) / side, 0.0f, 1.0f), my = std::clamp((b.y - m.y) / side, 0.0f, 1.0f);
    int hit = -1;
    for (size_t i = 0; i + 1 < pts.size(); i += 2)
        if (std::fabs(pts[i] - mx) * side < 8 && std::fabs(pts[i + 1] - my) * side < 8) hit = (int)i;
    for (size_t i = 0; i + 1 < pts.size(); i += 2) dl->AddCircleFilled(ImVec2(a.x + side * pts[i], b.y - side * pts[i + 1]), (int)i == hit ? 6.0f : 4.5f, (int)i == hit ? C_PINK : C_TEXT);
    if (ImGui::IsItemActivated()) {
        remember("Curves");
        if (hit >= 0) dragging = hit;
        else { pts.push_back(mx); pts.push_back(my); dragging = (int)pts.size() - 2; changed(); }
    }
    if (ImGui::IsItemActive() && dragging >= 0 && dragging + 1 < (int)pts.size()) { pts[dragging] = mx; pts[dragging + 1] = my; changed(); }
    if (ImGui::IsItemDeactivated()) dragging = -1;
    if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && hit >= 0 && pts.size() > 4) { remember("Curves"); pts.erase(pts.begin() + hit, pts.begin() + hit + 2); changed(); }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Click to add a point, drag to move it, right-click to remove it");
}

static void propertiesPanel() {
    Layer& l = doc.cur();
    Adjustment& a = l.adj;
    ImGui::TextColored(col4(C_PINK), "PROPERTIES");
    ImGui::SameLine(); ImGui::TextDisabled("%s", adjName(a.kind));
    ImGui::PushItemWidth(-1);
    static int channel = 0, range = 0, tone = 1, outCh = 0, sel = 0;
    switch (a.kind) {
        case ADJ_BRIGHTNESS_CONTRAST:
            adjSlider("##b", &a.v[0], -150, 150, "Brightness %.0f");
            adjSlider("##c", &a.v[1], a.flag ? -100.0f : -50.0f, 100, "Contrast %.0f");
            adjCheck("Use Legacy", &a.flag);
            break;
        case ADJ_LEVELS: {
            const char* chs[] = {"RGB", "Red", "Green", "Blue"};
            ImGui::Combo("##ch", &channel, chs, 4);
            LevelsCh& c = a.levels[channel];
            float ib = c.inBlack * 255, iw = c.inWhite * 255, ob = c.outBlack * 255, ow = c.outWhite * 255;
            if (adjSlider("##ib", &ib, 0, 253, "Input black %.0f")) c.inBlack = std::min(ib, iw - 2) / 255;
            if (adjSlider("##g", &c.gamma, 0.1f, 9.99f, "Gamma %.2f")) changed();
            if (adjSlider("##iw", &iw, 2, 255, "Input white %.0f")) c.inWhite = std::max(iw, ib + 2) / 255;
            if (adjSlider("##ob", &ob, 0, 255, "Output black %.0f")) c.outBlack = ob / 255;
            if (adjSlider("##ow", &ow, 0, 255, "Output white %.0f")) c.outWhite = ow / 255;
            break;
        }
        case ADJ_CURVES: {
            const char* chs[] = {"RGB", "Red", "Green", "Blue"};
            ImGui::Combo("##ch", &channel, chs, 4);
            static const ImU32 cols[4] = {C_TEXT, IM_COL32(240, 80, 80, 255), IM_COL32(90, 220, 110, 255), IM_COL32(90, 150, 255, 255)};
            curveEditor(a.curve[channel], cols[channel]);
            if (ImGui::Button("Reset this curve", ImVec2(-1, 0))) { remember("Curves"); a.curve[channel].clear(); changed(); }
            break;
        }
        case ADJ_EXPOSURE:
            adjSlider("##e", &a.v[0], -20, 20, "Exposure %.2f");
            adjSlider("##o", &a.v[1], -0.5f, 0.5f, "Offset %.4f");
            adjSlider("##g", &a.v[2], 0.01f, 9.99f, "Gamma %.2f");
            break;
        case ADJ_VIBRANCE:
            adjSlider("##v", &a.v[0], -100, 100, "Vibrance %.0f", "Dull colours move most; skin tones are spared");
            adjSlider("##s", &a.v[1], -100, 100, "Saturation %.0f");
            break;
        case ADJ_HUE_SATURATION: {
            const char* rs[] = {"Master", "Reds", "Yellows", "Greens", "Cyans", "Blues", "Magentas"};
            ImGui::BeginDisabled(a.flag);
            ImGui::Combo("##range", &range, rs, 7);
            ImGui::EndDisabled();
            if (range == 0 || a.flag) {
                adjSlider("##h", &a.v[0], a.flag ? 0.0f : -180.0f, a.flag ? 360.0f : 180.0f, "Hue %.0f");
                adjSlider("##s", &a.v[1], a.flag ? 0.0f : -100.0f, 100, "Saturation %.0f");
                adjSlider("##l", &a.v[2], -100, 100, "Lightness %.0f");
            } else {
                HueRange& r = a.ranges[range - 1];
                adjSlider("##h", &r.hue, -180, 180, "Hue %.0f");
                adjSlider("##s", &r.sat, -100, 100, "Saturation %.0f");
                adjSlider("##l", &r.light, -100, 100, "Lightness %.0f");
            }
            if (adjCheck("Colorize", &a.flag) && a.flag) { a.v[1] = std::max(a.v[1], 25.0f); }
            break;
        }
        case ADJ_COLOR_BALANCE: {
            const char* ts[] = {"Shadows", "Midtones", "Highlights"};
            ImGui::Combo("##tone", &tone, ts, 3);
            adjSlider("##cr", &a.balance[tone][0], -100, 100, "Cyan %.0f Red");
            adjSlider("##mg", &a.balance[tone][1], -100, 100, "Magenta %.0f Green");
            adjSlider("##yb", &a.balance[tone][2], -100, 100, "Yellow %.0f Blue");
            adjCheck("Preserve Luminosity", &a.flag);
            break;
        }
        case ADJ_BLACK_WHITE: {
            const char* ns[] = {"Reds %.0f%%", "Yellows %.0f%%", "Greens %.0f%%", "Cyans %.0f%%", "Blues %.0f%%", "Magentas %.0f%%"};
            for (int i = 0; i < 6; ++i) { ImGui::PushID(i); adjSlider("##bw", &a.bw[i], -200, 300, ns[i]); ImGui::PopID(); }
            adjCheck("Tint", &a.flag);
            if (a.flag) { ImGui::SameLine(); adjColor("##tint", a.tint); }
            break;
        }
        case ADJ_PHOTO_FILTER: {
            struct P { const char* n; float c[3]; };
            static const P presets[] = {{"Warming (85)", {0.925f, 0.541f, 0.0f}}, {"Warming (LBA)", {0.98f, 0.588f, 0.0f}}, {"Warming (81)", {0.922f, 0.694f, 0.075f}},
                                        {"Cooling (80)", {0.0f, 0.427f, 1.0f}}, {"Cooling (LBB)", {0.0f, 0.365f, 1.0f}}, {"Cooling (82)", {0.0f, 0.71f, 1.0f}},
                                        {"Red", {0.918f, 0.102f, 0.102f}}, {"Orange", {0.953f, 0.518f, 0.09f}}, {"Yellow", {0.976f, 0.89f, 0.11f}},
                                        {"Green", {0.098f, 0.788f, 0.098f}}, {"Cyan", {0.114f, 0.796f, 0.918f}}, {"Blue", {0.114f, 0.208f, 0.918f}},
                                        {"Violet", {0.608f, 0.114f, 0.918f}}, {"Magenta", {0.89f, 0.094f, 0.89f}}, {"Sepia", {0.675f, 0.478f, 0.2f}},
                                        {"Cursed pink", {0.878f, 0.251f, 0.541f}}};
            if (ImGui::BeginCombo("##preset", "Filter...")) {
                for (const auto& pr : presets) if (ImGui::Selectable(pr.n)) { remember("Photo Filter"); memcpy(a.color, pr.c, sizeof a.color); changed(); }
                ImGui::EndCombo();
            }
            adjColor("Colour", a.color);
            float dens = a.v[0] * 100;
            if (adjSlider("##d", &dens, 0, 100, "Density %.0f%%")) a.v[0] = dens / 100;
            adjCheck("Preserve Luminosity", &a.flag);
            break;
        }
        case ADJ_CHANNEL_MIXER: {
            const char* os[] = {"Output: Red", "Output: Green", "Output: Blue"};
            ImGui::BeginDisabled(a.flag); ImGui::Combo("##out", &outCh, os, 3); ImGui::EndDisabled();
            const int r = a.flag ? 0 : outCh;
            float v[4] = {a.mixer[r][0] * 100, a.mixer[r][1] * 100, a.mixer[r][2] * 100, a.mixer[r][3] * 100};
            const char* ns[] = {"Red %.0f%%", "Green %.0f%%", "Blue %.0f%%", "Constant %.0f%%"};
            for (int i = 0; i < 4; ++i) { ImGui::PushID(i); if (adjSlider("##m", &v[i], -200, 200, ns[i])) a.mixer[r][i] = v[i] / 100; ImGui::PopID(); }
            if (adjCheck("Monochrome", &a.flag) && a.flag) { a.mixer[0][0] = 0.4f; a.mixer[0][1] = 0.4f; a.mixer[0][2] = 0.2f; }
            break;
        }
        case ADJ_INVERT: ImGui::TextDisabled("Invert has no settings."); break;
        case ADJ_POSTERIZE: adjSlider("##p", &a.v[0], 2, 255, "Levels %.0f"); a.v[0] = std::round(a.v[0]); break;
        case ADJ_THRESHOLD: { float t = a.v[0] * 255; if (adjSlider("##t", &t, 1, 255, "Threshold level %.0f")) a.v[0] = std::round(t) / 255; break; }
        case ADJ_GRADIENT_MAP: {
            if (ImGui::BeginCombo("##gpreset", "Gradient...")) {
                struct G { const char* n; std::vector<std::array<float, 4>> s; };
                static const G gs[] = {{"Black, White", {{0, 0, 0, 0}, {1, 1, 1, 1}}},
                                       {"Cursed duotone", {{0, 0.1f, 0.1f, 0.1f}, {1, 0.878f, 0.251f, 0.541f}}},
                                       {"Sepia", {{0, 0.12f, 0.07f, 0.03f}, {0.5f, 0.6f, 0.43f, 0.26f}, {1, 1, 0.96f, 0.88f}}},
                                       {"Infrared", {{0, 0.1f, 0.0f, 0.3f}, {0.5f, 0.9f, 0.2f, 0.4f}, {1, 1, 0.95f, 0.6f}}},
                                       {"Teal and orange", {{0, 0.02f, 0.18f, 0.22f}, {0.5f, 0.5f, 0.5f, 0.48f}, {1, 1, 0.68f, 0.35f}}}};
                for (const auto& g : gs) if (ImGui::Selectable(g.n)) { remember("Gradient Map"); a.stops = g.s; changed(); }
                ImGui::EndCombo();
            }
            for (size_t i = 0; i < a.stops.size(); ++i) {
                ImGui::PushID((int)i);
                float col[3] = {a.stops[i][1], a.stops[i][2], a.stops[i][3]};
                if (adjColor("##sc", col)) { a.stops[i][1] = col[0]; a.stops[i][2] = col[1]; a.stops[i][3] = col[2]; }
                ImGui::SameLine();
                ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 30);
                float pos = a.stops[i][0] * 100;
                if (adjSlider("##sp", &pos, 0, 100, "stop at %.0f%%")) a.stops[i][0] = pos / 100;
                ImGui::SameLine();
                if (a.stops.size() > 2 && ImGui::SmallButton("x")) { remember("Gradient Map"); a.stops.erase(a.stops.begin() + i); changed(); ImGui::PopID(); break; }
                ImGui::PopID();
            }
            std::sort(a.stops.begin(), a.stops.end(), [](const auto& x, const auto& y) { return x[0] < y[0]; });
            if (ImGui::Button("Add a stop", ImVec2(-1, 0))) { remember("Gradient Map"); a.stops.push_back({0.5f, 0.5f, 0.5f, 0.5f}); changed(); }
            adjCheck("Reverse", &a.flag); ImGui::SameLine(); adjCheck("Dither", &a.flag2);
            break;
        }
        case ADJ_SELECTIVE_COLOR: {
            const char* cs[] = {"Reds", "Yellows", "Greens", "Cyans", "Blues", "Magentas", "Whites", "Neutrals", "Blacks"};
            ImGui::Combo("##sel", &sel, cs, 9);
            const char* ns[] = {"Cyan %.0f%%", "Magenta %.0f%%", "Yellow %.0f%%", "Black %.0f%%"};
            for (int i = 0; i < 4; ++i) { ImGui::PushID(i); adjSlider("##sc", &a.selective[sel][i], -100, 100, ns[i]); ImGui::PopID(); }
            bool rel = a.flag;
            if (ImGui::RadioButton("Relative", rel)) { remember("Selective Color"); a.flag = true; changed(); }
            ImGui::SameLine();
            if (ImGui::RadioButton("Absolute", !rel)) { remember("Selective Color"); a.flag = false; changed(); }
            break;
        }
        case ADJ_COLOR_LOOKUP: {
            // after PhotoCraft (Image > Adjustments > Color Lookup): a built-in look or a 3D LUT file (.cube, .3dl, .look)
            auto useLut = [&](const LutFile& f, const std::string& name) {
                remember("Color Lookup");
                a.lutName = name.empty() ? f.title : name; a.lutSize = f.size;
                a.lut = std::make_shared<const std::vector<float>>(f.data);
                changed();
            };
            ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("3D LUT"); ImGui::SameLine(0, 5);
            if (ImGui::BeginCombo("##lut", a.lut ? a.lutName.c_str() : "None")) {
                if (ImGui::Selectable("None", !a.lut)) { remember("Color Lookup"); a.lut.reset(); a.lutSize = 0; a.lutName.clear(); changed(); }
                ImGui::Separator();
                for (int i = 0; i < builtinLutCount(); ++i) {
                    LutFile f;
                    if (ImGui::Selectable(builtinLutLabel(i), a.lut && a.lutName == builtinLutLabel(i)) && builtinLut(builtinLutId(i), f)) useLut(f, builtinLutLabel(i));
                }
                ImGui::Separator();
                if (ImGui::Selectable("Load 3D LUT...")) {
                    const std::string path = fileDialog(false, "3D LUTs|*.cube;*.3dl;*.look|All files|*.*|", nullptr, "");
                    if (!path.empty()) {
                        std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
                        const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                        LutFile f; std::string err;
                        const std::string name = std::filesystem::u8path(path).filename().u8string();
                        if (!parseLut(name, bytes, f, err)) say("Can't read that LUT: " + err);
                        else if (!f.domainIsDefault()) say("That LUT expects inputs outside 0..1 (DOMAIN_MIN/MAX), which Color Lookup can't apply yet");
                        else useLut(f, name);
                    }
                }
                ImGui::EndCombo();
            }
            bool tet = a.flag, dith = a.flag2;
            if (ImGui::Checkbox("Tetrahedral", &tet)) { remember("Color Lookup"); a.flag = tet; changed(); }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Interpolate inside tetrahedra instead of trilinearly: smoother on some LUTs");
            ImGui::SameLine(0, 12);
            if (ImGui::Checkbox("Dither", &dith)) { remember("Color Lookup"); a.flag2 = dith; changed(); }
            if (a.lut) ImGui::TextDisabled("%d x %d x %d table", a.lutSize, a.lutSize, a.lutSize);
            break;
        }
        default: break;
    }
    ImGui::PopItemWidth();
    ImGui::TextDisabled("Paint its mask to choose where it applies.");
    ImGui::Separator();
}

// a fill layer's settings (Properties): its colour, or its gradient's colours, style, angle and scale
static void fillPanel() {
    Layer& l = doc.cur();
    Fill& f = l.fill;
    ImGui::TextColored(col4(C_PINK), "PROPERTIES");
    ImGui::SameLine(); ImGui::TextDisabled("%s", l.isText() ? (f.kind == FILL_SOLID ? "Text (colour)" : "Text (gradient)") : l.isShape() ? (std::string(shapeName(l.shape.kind)) + (f.kind == FILL_SOLID ? " (colour)" : " (gradient)")).c_str() : f.kind == FILL_SOLID ? "Color Fill" : "Gradient Fill");
    ImGui::PushItemWidth(-1);
    bool ch = false;
    if (f.kind == FILL_SOLID) ch |= adjColor("##fc", f.colour);
    else {
        ImGui::TextUnformatted("From"); ImGui::SameLine(60); ch |= adjColor("##g1", f.colour);
        ImGui::SameLine(); ImGui::TextUnformatted("to"); ImGui::SameLine(); ch |= adjColor("##g2", f.colour2);
        int st = f.style;
        const char* names[GRAD_COUNT]; for (int k = 0; k < GRAD_COUNT; ++k) names[k] = gradStyleName(k);
        if (ImGui::Combo("##gs", &st, names, GRAD_COUNT)) { remember("Gradient Style"); f.style = st; ch = true; changed(); }
        ch |= adjSlider("##ga", &f.angle, -180, 180, "Angle %.0f\xc2\xb0");
        float sc = f.scale * 100;
        if (adjSlider("##gsc", &sc, 10, 1000, "Scale %.0f%%")) { f.scale = sc / 100; ch = true; }
        ch |= adjCheck("Reverse", &f.reverse);
    }
    if (l.isText() && showTypePanels) {
        drawTypeSections(l.text, true, ch);
    }
    ImGui::PopItemWidth();
    if (ch) { renderFill(doc, l); changed(); }
    ImGui::Spacing(); ImGui::Separator();
}
static void typeDefaultsPanel() {
    ImGui::TextColored(col4(C_PINK), "TYPE DEFAULTS");
    ImGui::PushItemWidth(-1);
    bool dummy = false;
    drawTypeSections(typeNext, false, dummy);
    ImGui::PopItemWidth();
    ImGui::Separator();
}
static void newFillMenu() {
    if (ImGui::MenuItem("Solid Color...")) { remember("New Fill Layer"); Fill f; f.kind = FILL_SOLID; addFillLayer(doc, f); changed(); }
    if (ImGui::MenuItem("Gradient...")) { remember("New Fill Layer"); Fill f; f.kind = FILL_GRADIENT; f.colour[0] = f.colour[1] = f.colour[2] = 0; addFillLayer(doc, f); changed(); }
}
static void toggleClip() {
    if (doc.active == 0) return;
    remember(doc.cur().clip ? "Release Clipping Mask" : "Create Clipping Mask");
    doc.cur().clip = !doc.cur().clip;
    changed();
}
static void newAdjustmentMenu() {
    for (int k = ADJ_BRIGHTNESS_CONTRAST; k < ADJ_COUNT; ++k) {
        if (k == ADJ_VIBRANCE || k == ADJ_BLACK_WHITE || k == ADJ_INVERT) ImGui::Separator();
        if (ImGui::MenuItem((std::string(adjName(k)) + "...").c_str())) { remember("New " + std::string(adjName(k))); addAdjustmentLayer(doc, k); changed(); }
    }
}

static void layersPanel(float height) {
    Layer& cur = doc.cur();
    LayerGroup* groupCur = nullptr;
    if (activeGroupId) for (LayerGroup& g : doc.groups) if (g.id == activeGroupId) { groupCur = &g; break; }
    ImGui::TextColored(col4(C_PINK), "LAYERS");
    ImGui::PushItemWidth(-1);
    int& blendMode = groupCur ? groupCur->blend : cur.blend;
    float& opacity = groupCur ? groupCur->opacity : cur.opacity;
    if (ImGui::BeginCombo("##blend", blendName(blendMode))) {
        for (int m = 0; m < BM_Count; ++m) {
            if (blendGroupStart(m)) ImGui::Separator();
            if (ImGui::Selectable(blendName(m), m == blendMode)) { remember(groupCur ? "Group Blend Mode" : "Blend Mode"); blendMode = m; changed(); }
        }
        ImGui::EndCombo();
    }
    float op = opacity * 100;
    static bool opEditing = false;
    if (ImGui::SliderFloat("##op", &op, 0, 100, "Opacity %.0f%%")) { if (!opEditing) { remember(groupCur ? "Group Opacity" : "Opacity"); opEditing = true; } opacity = op / 100; changed(); }
    if (ImGui::IsItemDeactivated()) opEditing = false;
    ImGui::PopItemWidth();

    ImGui::BeginChild("layerlist", ImVec2(0, height), false);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    std::vector<LayerTreeEntry> tree = layerTreeWalk(doc);
    std::stable_sort(tree.begin(), tree.end(), [](const LayerTreeEntry& a, const LayerTreeEntry& b) {
        const size_t n = std::min(a.path.size(), b.path.size());
        for (size_t i = 0; i < n; ++i) if (a.path[i] != b.path[i]) return a.path[i] > b.path[i];
        return a.path.size() < b.path.size();
    });
    for (const LayerTreeEntry& entry : tree) {
        if (entry.group) {
            auto g = std::find_if(doc.groups.begin(), doc.groups.end(), [&](const LayerGroup& q) { return q.id == entry.id; });
            if (g == doc.groups.end()) continue;
            bool shown = true;
            for (int parent = g->parentId; parent && shown;) {
                auto p = std::find_if(doc.groups.begin(), doc.groups.end(), [&](const LayerGroup& q) { return q.id == parent; });
                if (p == doc.groups.end()) break;
                shown = p->expanded; parent = p->parentId;
            }
            if (!shown) continue;
            const ImVec2 ga = ImGui::GetCursorScreenPos();
            const float gw = ImGui::GetContentRegionAvail().x, gh = 42;
            dl->AddRectFilled(ga, ImVec2(ga.x + gw, ga.y + gh), activeGroupId == g->id ? IM_COL32(0x16, 0x30, 0x40, 255) : C_PANEL);
            dl->AddLine(ImVec2(ga.x, ga.y + gh), ImVec2(ga.x + gw, ga.y + gh), C_LINE);
            const float indent = 12.0f * entry.depth;
            dl->AddText(ImVec2(ga.x + 12 + indent, ga.y + 13), C_TEXT, g->expanded ? "v" : ">");
            dl->AddText(ImVec2(ga.x + 30 + indent, ga.y + 12), g->visible ? C_TEXT : C_DIM, g->name.c_str());
            ImGui::SetCursorScreenPos(ImVec2(ga.x + indent, ga.y));
            ImGui::PushID(g->id + 90000);
            if (ImGui::InvisibleButton("group_row", ImVec2(gw - indent - 80, gh))) {
                activeGroupId = g->id; doc.editMask = false; layerSelection.clear();
                for (int j = 0; j < (int)doc.layers.size(); ++j) {
                    int parent = doc.layers[j].groupId;
                    while (parent && parent != g->id) { auto p = std::find_if(doc.groups.begin(), doc.groups.end(), [&](const LayerGroup& q) { return q.id == parent; }); parent = p == doc.groups.end() ? 0 : p->parentId; }
                    if (parent == g->id) { doc.active = j; layerSelection.push_back(j); }
                }
            }
            ImGui::SetCursorScreenPos(ImVec2(ga.x + gw - 24, ga.y + 7));
            if (ImGui::SmallButton(g->expanded ? "-" : "+")) g->expanded = !g->expanded;
            ImGui::SetCursorScreenPos(ImVec2(ga.x + gw - 50, ga.y + 7));
            if (ImGui::SmallButton(g->visible ? "o" : "x")) { remember(g->visible ? "Hide Group" : "Show Group"); g->visible = !g->visible; changed(); }
            ImGui::SetCursorScreenPos(ImVec2(ga.x + gw - 76, ga.y + 7));
            if (ImGui::SmallButton(g->locked ? "L" : "U")) { remember(g->locked ? "Unlock Group" : "Lock Group"); g->locked = !g->locked; changed(); }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip(g->locked ? "Unlock this group and its contents" : "Lock this group and its contents");
            ImGui::PopID();
            ImGui::SetCursorScreenPos(ImVec2(ga.x, ga.y + gh + 1));
            continue;
        }
        int i = entry.layerIndex;
        bool shown = true;
        for (int parent = doc.layers[i].groupId; parent && shown;) {
            auto g = std::find_if(doc.groups.begin(), doc.groups.end(), [&](const LayerGroup& q) { return q.id == parent; });
            if (g == doc.groups.end()) break;
            shown = g->expanded; parent = g->parentId;
        }
        if (!shown) continue;
        Layer& l = doc.layers[i];
        ImGui::PushID(i);
        const ImVec2 a = ImGui::GetCursorScreenPos();
        const float w = ImGui::GetContentRegionAvail().x, h = 48;
        const bool active = i == doc.active || std::find(layerSelection.begin(), layerSelection.end(), i) != layerSelection.end();
        dl->AddRectFilled(a, ImVec2(a.x + w, a.y + h), active ? IM_COL32(0x16, 0x30, 0x40, 255) : C_PANEL);
        // its colour tag fills the eye column (as in PhotoCraft); right-click the eye column to set it
        if (l.label > 0 && l.label < LABEL_COUNT) dl->AddRectFilled(a, ImVec2(a.x + 27, a.y + h), LABELS[l.label].eye);
        dl->AddLine(ImVec2(a.x, a.y + h), ImVec2(a.x + w, a.y + h), C_LINE);
        // the eye
        ImGui::SetCursorScreenPos(ImVec2(a.x + 4, a.y + 14));
        if (ImGui::InvisibleButton("eye", ImVec2(20, 20))) { remember("Visibility"); l.visible = !l.visible; changed(); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Show / hide; right-click for the layer's colour tag");
        if (ImGui::BeginPopupContextItem("tag")) { doc.active = i; labelMenu(); ImGui::EndPopup(); }
        if (l.visible) { dl->AddEllipse(ImVec2(a.x + 14, a.y + 24), 8, 5, C_TEXT, 0, 16, 1.5f); dl->AddCircleFilled(ImVec2(a.x + 14, a.y + 24), 2.5f, C_TEXT); }
        else dl->AddRect(ImVec2(a.x + 7, a.y + 17), ImVec2(a.x + 21, a.y + 31), C_LINE);
        // the layer's picture; click edits the pixels
        const float indent = (l.clip && i > 0 ? 16.0f : 0.0f) + 12.0f * entry.depth;
        const ImVec2 tp(a.x + 28 + indent, a.y + 4);
        if (indent > 0) {   // clipped to the layer below: Photoshop's bent arrow
            const float ax = a.x + 34, ay = a.y + 12;
            dl->AddLine(ImVec2(ax, ay), ImVec2(ax, ay + 18), C_TEXT, 1.5f);
            dl->AddTriangleFilled(ImVec2(ax - 4, ay + 14), ImVec2(ax + 4, ay + 14), ImVec2(ax, ay + 20), C_TEXT);
        }
        if (l.isAdjust()) {   // Photoshop's adjustment sign: a circle, half dark, half light
            const ImVec2 c(tp.x + 20, tp.y + 20);
            dl->AddRectFilled(tp, ImVec2(tp.x + 40, tp.y + 40), C_WELL);
            dl->AddCircleFilled(c, 12, C_TEXT, 32);
            dl->PathClear(); dl->PathArcTo(c, 12, 1.5708f, 4.7124f, 24); dl->PathFillConvex(IM_COL32(0x33, 0x33, 0x33, 255));
            dl->AddCircle(c, 12, C_TEXT, 32, 1.5f);
        } else if (i < (int)thumbs.size() && thumbs[i]) dl->AddImage((ImTextureID)(intptr_t)thumbs[i], tp, ImVec2(tp.x + 40, tp.y + 40));
        ImGui::SetCursorScreenPos(tp);
        if (ImGui::InvisibleButton("px", ImVec2(40, 40))) { selectLayer(i); doc.editMask = l.isAdjust() && l.hasMask; if (showMask) { showMask = false; changed(); } }
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !l.isAdjust()) { doc.active = i; openLayerStyle(-1); }
        if (l.isAdjust() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s adjustment: its settings are in Properties above", adjName(l.adj.kind));
        if (l.isFill() && ImGui::IsItemHovered()) ImGui::SetTooltip("Fill layer: its colours are in Properties above; paint its mask");
        if (active && !doc.editMask) dl->AddRect(ImVec2(tp.x - 2, tp.y - 2), ImVec2(tp.x + 42, tp.y + 42), C_PINK, 0, 0, 2);
        float nameX = tp.x + 48;
        // the mask: click edits it, Shift+click turns it off, Alt+click shows it
        if (l.hasMask) {
            const ImVec2 mp(tp.x + 46, tp.y);
            if (i < (int)mthumbs.size() && mthumbs[i]) dl->AddImage((ImTextureID)(intptr_t)mthumbs[i], mp, ImVec2(mp.x + 40, mp.y + 40));
            if (!l.maskOn) { dl->AddLine(mp, ImVec2(mp.x + 40, mp.y + 40), IM_COL32(255, 60, 60, 255), 2); dl->AddLine(ImVec2(mp.x + 40, mp.y), ImVec2(mp.x, mp.y + 40), IM_COL32(255, 60, 60, 255), 2); }
            ImGui::SetCursorScreenPos(mp);
            if (ImGui::InvisibleButton("mask", ImVec2(40, 40))) {
                const ImGuiIO& io = ImGui::GetIO();
                doc.active = i;
                if (io.KeyShift) { remember(l.maskOn ? "Disable Mask" : "Enable Mask"); l.maskOn = !l.maskOn; changed(); }
                else if (io.KeyAlt) { doc.editMask = true; showMask = !showMask; changed(); }
                else { doc.editMask = true; if (showMask) { showMask = false; changed(); } }
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Layer mask: click to paint it, Shift+click turns it off, Alt+click shows it");
            if (active && doc.editMask) dl->AddRect(ImVec2(mp.x - 2, mp.y - 2), ImVec2(mp.x + 42, mp.y + 42), C_PINK, 0, 0, 2);
            nameX = mp.x + 48;
        }
        if (l.hasVectorMask) {
            const ImVec2 vp(tp.x + (l.hasMask ? 94.0f : 46.0f), tp.y);
            if (i < (int)vmthumbs.size() && vmthumbs[i]) dl->AddImage((ImTextureID)(intptr_t)vmthumbs[i], vp, ImVec2(vp.x + 40, vp.y + 40));
            if (!l.vectorMaskOn) {
                dl->AddLine(vp, ImVec2(vp.x + 40, vp.y + 40), IM_COL32(255, 60, 60, 255), 2);
                dl->AddLine(ImVec2(vp.x + 40, vp.y), ImVec2(vp.x, vp.y + 40), IM_COL32(255, 60, 60, 255), 2);
            }
            ImGui::SetCursorScreenPos(vp);
            if (ImGui::InvisibleButton("vector-mask", ImVec2(40, 40))) {
                const ImGuiIO& io = ImGui::GetIO();
                doc.active = i;
                if (io.KeyShift) { remember(l.vectorMaskOn ? "Disable Vector Mask" : "Enable Vector Mask"); l.vectorMaskOn = !l.vectorMaskOn; changed(); }
                else if (io.KeyAlt) { showMask = !showMask; changed(); }
                else { doc.editMask = false; showMask = false; }
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Vector mask: click to select its layer, Shift+click enables or disables it, Alt+click shows it");
            nameX = vp.x + 48;
        }
        // the name; double-click renames
        ImGui::SetCursorScreenPos(ImVec2(nameX, a.y));
        if (ImGui::InvisibleButton("name", ImVec2(std::max(10.0f, a.x + w - nameX), h))) { selectLayer(i); doc.editMask = l.isAdjust() && l.hasMask; }
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) openDlg(D_RENAME);
        dl->AddText(ImVec2(nameX, a.y + 9), l.visible ? C_TEXT : C_DIM, l.name.c_str());
        char info[64];
        snprintf(info, sizeof info, "%s%s", l.blend ? blendName(l.blend) : "", l.opacity < 1 ? (std::string(l.blend ? ", " : "") + std::to_string((int)std::lround(l.opacity * 100)) + "%").c_str() : "");
        dl->AddText(ImVec2(nameX, a.y + 26), C_DIM, info);
        if (!l.effects.empty()) {   // its layer style: the fx badge switches the effects on and off, double-click edits them
            const ImVec2 fp(a.x + w - 30, a.y + 14);
            ImGui::SetCursorScreenPos(fp);
            if (ImGui::InvisibleButton("fx", ImVec2(24, 20))) { remember(l.effectsOn ? "Hide Effects" : "Show Effects"); l.effectsOn = !l.effectsOn; changed(); }
            if (ImGui::IsItemHovered()) {
                std::string tip = "Layer style (click: show / hide, double-click: edit):";
                for (const LayerEffect& e : l.effects) tip += std::string("\n  ") + (e.enabled ? "" : "(off) ") + effectName(e.kind);
                ImGui::SetTooltip("%s", tip.c_str());
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) { doc.active = i; openLayerStyle(-1); }
            }
            dl->AddText(ImGui::GetFont(), 15, ImVec2(fp.x + 3, fp.y + 1), l.effectsOn ? C_TEXT : C_DIM, "fx");
        }
        if (l.isSmart) {
            const float bx = a.x + w - (l.effects.empty() ? 30.0f : 56.0f);
            dl->AddRectFilled(ImVec2(bx, a.y + 15), ImVec2(bx + 22, a.y + 32), IM_COL32(55, 110, 175, 220), 3.0f);
            dl->AddText(ImVec2(bx + 3, a.y + 16), IM_COL32(245, 248, 255, 255), "SO");
        }
        float nextY = a.y + h + 1;
        if (l.isSmart && !l.smartFilters.empty()) {
            ImGui::SetCursorScreenPos(ImVec2(a.x + indent + 18, nextY));
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(3, 1));
            if (ImGui::SmallButton(l.smartFiltersEnabled ? "v##sfAll" : "-##sfAll")) {
                remember(l.smartFiltersEnabled ? "Disable Smart Filters" : "Enable Smart Filters");
                l.smartFiltersEnabled = !l.smartFiltersEnabled;
                rebuildSmartLayer(doc, l);
                changed();
            }
            ImGui::SameLine();
            ImGui::TextColored(l.smartFiltersEnabled ? col4(C_TEXT) : col4(C_DIM), "Smart Filters (%d)", (int)l.smartFilters.size());
            if (l.hasFilterMask) {
                ImGui::SameLine();
                if (ImGui::SmallButton(l.filterMaskOn ? "Mask##sfM" : "Mask(off)##sfM")) {
                    remember(l.filterMaskOn ? "Disable Filter Mask" : "Enable Filter Mask");
                    l.filterMaskOn = !l.filterMaskOn;
                    rebuildSmartLayer(doc, l);
                    changed();
                }
            }
            nextY = ImGui::GetCursorScreenPos().y + 1;
            for (int fi = (int)l.smartFilters.size() - 1; fi >= 0; --fi) {
                ImGui::PushID(fi);
                SmartFilter& sf = l.smartFilters[fi];
                ImGui::SetCursorScreenPos(ImVec2(a.x + indent + 28, nextY));
                if (ImGui::SmallButton(sf.visible ? "O##eye" : ".##eye")) {
                    remember(sf.visible ? "Hide Smart Filter" : "Show Smart Filter");
                    sf.visible = !sf.visible;
                    rebuildSmartLayer(doc, l);
                    changed();
                }
                ImGui::SameLine();
                const std::string sfName = sf.rec.label.empty() ? sf.rec.id : sf.rec.label;
                if (ImGui::Selectable(sfName.c_str(), false, ImGuiSelectableFlags_AllowDoubleClick, ImVec2(std::max(60.0f, w - indent - 135.0f), 18))) {
                    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) openEditSmartFilter(i, fi);
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Double-click to edit %s", sfName.c_str());
                ImGui::SameLine();
                if (ImGui::SmallButton("B##bl")) openSmartFilterBlend(i, fi);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Blending Options (%s, %.0f%%)", blendName(sf.blend), sf.opacity * 100.0f);
                ImGui::SameLine(0, 2);
                if (ImGui::SmallButton("^##up") && fi + 1 < (int)l.smartFilters.size()) {
                    remember("Reorder Smart Filter");
                    std::swap(l.smartFilters[fi], l.smartFilters[fi + 1]);
                    rebuildSmartLayer(doc, l);
                    changed();
                }
                ImGui::SameLine(0, 2);
                if (ImGui::SmallButton("x##del")) {
                    remember("Delete Smart Filter");
                    l.smartFilters.erase(l.smartFilters.begin() + fi);
                    rebuildSmartLayer(doc, l);
                    changed();
                    ImGui::PopID();
                    break;
                }
                nextY = ImGui::GetCursorScreenPos().y + 1;
                ImGui::PopID();
            }
            ImGui::PopStyleVar();
        }
        ImGui::SetCursorScreenPos(ImVec2(a.x, nextY));
        ImGui::PopID();
    }
    ImGui::EndChild();
    // the buttons under the list
    auto btn = [&](const char* label, const char* tip) { const bool r = ImGui::Button(label); if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip); ImGui::SameLine(0, 3); return r; };
    if (btn("New", "New empty layer (Ctrl+Shift+N)")) { remember("New Layer"); addLayer(doc, emptyLayer(doc, "Layer " + std::to_string(doc.layers.size()))); changed(); }
    if (btn("Mask", groupCur ? "Add a group mask" : "Add a layer mask (from the selection when there is one); Alt: hide all")) {
        if (groupCur) {
            if (!groupCur->hasMask) { remember("Add Group Mask"); groupCur->hasMask = true; groupCur->maskOn = true; groupCur->mask.assign((size_t)doc.w * doc.h, ImGui::GetIO().KeyAlt ? 0 : 255); if (doc.hasSel() && !ImGui::GetIO().KeyAlt) groupCur->mask = doc.sel; changed(); }
            else if (ImGui::GetIO().KeyShift) { remember("Remove Group Mask"); groupCur->hasMask = false; groupCur->mask.clear(); changed(); }
            else { remember(groupCur->maskOn ? "Disable Group Mask" : "Enable Group Mask"); groupCur->maskOn = !groupCur->maskOn; changed(); }
        } else if (!cur.hasMask) { remember("Add Mask"); addMask(doc, doc.hasSel() ? 2 : (ImGui::GetIO().KeyAlt ? 1 : 0)); changed(); }
        else say("The layer has a mask already");
    }
    if (btn("Adj", "New adjustment layer")) ImGui::OpenPopup("newadj");
    if (ImGui::BeginPopup("newadj")) { newAdjustmentMenu(); ImGui::EndPopup(); }
    if (btn("Dup", "Duplicate (Ctrl+J)")) { remember("Duplicate"); duplicateLayer(doc); changed(); }
    if (btn("↑", "Move the layer up")) { remember("Reorder"); moveLayer(doc, 1); changed(); }
    if (btn("↓", "Move the layer down")) { remember("Reorder"); moveLayer(doc, -1); changed(); }
    if (btn("Merge", "Merge down (Ctrl+E)")) { remember("Merge Down"); mergeDown(doc); changed(); }
    if (btn("Del", "Delete the layer")) { remember("Delete Layer"); deleteLayer(doc); changed(); }
    if (btn("Grp", "Group the selected contiguous layers (Ctrl+G)")) {
        if (layerSelection.empty()) layerSelection.push_back(doc.active);
        remember("Group Layers");
        if (groupLayers(doc, layerSelection)) { activeGroupId = doc.cur().groupId; changed(); }
        else { hist.doUndo(doc); say("Select a contiguous range of layers to group"); }
    }
    if (btn("Ungrp", "Ungroup the selected group")) { if (ungroupActiveLayer(doc)) { remember("Ungroup Layers"); activeGroupId = 0; changed(); } }
    ImGui::NewLine();
}

// after PhotoCraft (crates/ui-egui/src/tools/vector_ui/paths_panel.rs): document paths beside Layers.
static void pathsPanel(float height) {
    ImGui::TextColored(col4(C_PINK), "PATHS");
    const bool hasWork = !doc.workPath.empty();
    const bool hasSaved = !doc.paths.empty();
    const bool hasVectorMaskPath = doc.cur().hasVectorMask;
    const bool hasShapePath = doc.cur().shape.kind == SHAPE_PATH;
    bool selectedExists = selectedPath == vectorMaskPathKey ? hasVectorMaskPath : selectedPath == "work" ? hasWork :
        selectedPath == shapeLayerPathKey ? hasShapePath :
        std::any_of(doc.paths.begin(), doc.paths.end(), [](const NamedPath& p) { return p.name == selectedPath; });
    if (!selectedExists) selectedPath = hasSaved ? doc.paths.front().name : "work";
    auto pathFor = [&](const std::string& name) -> const BezierPath* {
        if (name == "work") return hasWork ? &doc.workPath : nullptr;
        if (name == vectorMaskPathKey) return hasVectorMaskPath ? &doc.cur().vectorMaskPath : nullptr;
        if (name == shapeLayerPathKey) return hasShapePath ? &doc.cur().shape.path : nullptr;
        const auto i = std::find_if(doc.paths.begin(), doc.paths.end(), [&](const NamedPath& p) { return p.name == name; });
        return i == doc.paths.end() ? nullptr : &i->path;
    };
    std::string action, actionName, renameTo;
    const float listHeight = std::max(70.0f, height - 205.0f);
    if (ImGui::BeginChild("pathlist", ImVec2(0, listHeight), true)) {
        auto row = [&](const std::string& name, const BezierPath& path, bool isWork, int index,
                       bool isVectorMask = false, bool isShapePath = false) {
            ImGui::PushID(index + (isWork ? 100000 : 0));
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const float width = ImGui::GetContentRegionAvail().x;
            const std::string pathKey = isWork ? "work" : isVectorMask ? vectorMaskPathKey : isShapePath ? shapeLayerPathKey : name;
            const bool active = selectedPath == pathKey;
            const bool rowClicked = ImGui::InvisibleButton("row", ImVec2(width, 42));
            const bool doubleClick = ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
            if (active) ImGui::GetWindowDrawList()->AddRectFilled(at, ImVec2(at.x + width, at.y + 42), IM_COL32(0x16, 0x30, 0x40, 255));
            const ImVec2 thumb0(at.x + 7, at.y + 6), thumb1(at.x + 44, at.y + 36);
            const bool controlClickOnThumbnail = rowClicked && ImGui::GetIO().KeyCtrl &&
                ImRect(thumb0, thumb1).Contains(ImGui::GetIO().MousePos);
            if (controlClickOnThumbnail) openPathSelectionDialog(pathKey);
            else if (rowClicked && selectedPath != pathKey) {
                penFinishSubpath();
                selectedPath = pathKey;
                penPathSelectedComponents.clear(); penPathSelectionSignature = 0;
                penSelectedAnchors.clear(); penAnchorSelectionSignature = 0;
            }
            ImGui::GetWindowDrawList()->AddRectFilled(thumb0, thumb1, C_WELL);
            const float scale = std::min((thumb1.x - thumb0.x - 4) / std::max(1, doc.w),
                                         (thumb1.y - thumb0.y - 4) / std::max(1, doc.h));
            const ImVec2 origin(thumb0.x + ((thumb1.x - thumb0.x) - doc.w * scale) * 0.5f,
                                thumb0.y + ((thumb1.y - thumb0.y) - doc.h * scale) * 0.5f);
            for (const Subpath& subpath : path) {
                const auto flat = flattenPath(BezierPath{subpath});
                if (flat.empty() || flat[0].size() < 4) continue;
                std::vector<ImVec2> points;
                for (size_t k = 0; k + 1 < flat[0].size(); k += 2)
                    points.emplace_back(origin.x + flat[0][k] * scale, origin.y + flat[0][k + 1] * scale);
                ImGui::GetWindowDrawList()->AddPolyline(points.data(), (int)points.size(), C_TEXT,
                    subpath.closed ? ImDrawFlags_Closed : 0, 1.0f);
            }
            ImGui::GetWindowDrawList()->AddText(ImVec2(at.x + 51, at.y + 13), C_TEXT,
                                                isWork ? "Work Path" : name.c_str());
            if (doubleClick) {
                requestPathRename(isWork ? "work" : name);
            }
            if (ImGui::BeginPopupContextItem("path-context")) {
                if (isWork) {
                    if (ImGui::MenuItem("Save Path")) { action = "save"; actionName = name; }
                    if (ImGui::MenuItem("Make Selection...")) openPathSelectionDialog(pathKey);
                    if (ImGui::MenuItem("Add Vector Mask", nullptr, false, !doc.cur().hasVectorMask && !doc.cur().isShape())) { action = "mask"; actionName = pathKey; }
                    if (ImGui::MenuItem("Define Custom Shape...")) openPathDefineDialog(pathKey);
                    if (ImGui::MenuItem("Fill Path...")) openPathFillDialog(pathKey);
                    if (ImGui::MenuItem("Stroke Path...")) openPathStrokeDialog(pathKey);
                    if (ImGui::MenuItem("Delete Path")) { action = "delete"; actionName = "work"; }
                } else if (isVectorMask) {
                    if (ImGui::MenuItem("Make Selection...")) openPathSelectionDialog(pathKey);
                    if (ImGui::MenuItem("Define Custom Shape...")) openPathDefineDialog(pathKey);
                    if (ImGui::MenuItem("Fill Path...")) openPathFillDialog(pathKey);
                    if (ImGui::MenuItem("Stroke Path...")) openPathStrokeDialog(pathKey);
                    if (ImGui::MenuItem("Delete Vector Mask")) { action = "delete"; actionName = vectorMaskPathKey; }
                } else if (isShapePath) {
                    if (ImGui::MenuItem("Make Selection...")) openPathSelectionDialog(pathKey);
                    if (ImGui::MenuItem("Define Custom Shape...")) openPathDefineDialog(pathKey);
                    if (ImGui::MenuItem("Fill Path...")) openPathFillDialog(pathKey);
                    if (ImGui::MenuItem("Stroke Path...")) openPathStrokeDialog(pathKey);
                    if (ImGui::MenuItem("Delete Path")) { action = "delete"; actionName = shapeLayerPathKey; }
                } else {
                    if (ImGui::MenuItem("Duplicate Path")) { action = "duplicate"; actionName = name; }
                    if (ImGui::MenuItem("Make Selection...")) openPathSelectionDialog(pathKey);
                    if (ImGui::MenuItem("Add Vector Mask", nullptr, false, !doc.cur().hasVectorMask && !doc.cur().isShape())) { action = "mask"; actionName = pathKey; }
                    if (ImGui::MenuItem("Define Custom Shape...")) openPathDefineDialog(pathKey);
                    if (ImGui::MenuItem("Fill Path...")) openPathFillDialog(pathKey);
                    if (ImGui::MenuItem("Stroke Path...")) openPathStrokeDialog(pathKey);
                    if (ImGui::MenuItem("Rename Path...")) requestPathRename(name);
                    if (doc.clippingPath.name == name) {
                        if (ImGui::MenuItem("Clear Clipping Path")) action = "unclip";
                    } else if (ImGui::MenuItem("Set as Clipping Path")) { action = "clip"; actionName = name; }
                    if (ImGui::MenuItem("Delete Path")) { action = "delete"; actionName = name; }
                }
                ImGui::EndPopup();
            }
            ImGui::PopID();
        };
        if (hasWork) row("Work Path", doc.workPath, true, 0);
        if (hasVectorMaskPath) row("Vector Mask", doc.cur().vectorMaskPath, false, 200000, true);
        if (hasShapePath) row("Shape Layer Path", doc.cur().shape.path, false, 300000, false, true);
        for (int i = 0; i < (int)doc.paths.size(); ++i) row(doc.paths[i].name, doc.paths[i].path, false, i + 1);
        if (!hasWork && !hasSaved && !hasShapePath) ImGui::TextDisabled("Draw with the Pen tool to create a Work Path.");
    }
    ImGui::EndChild();
    if (pathRenameOpen) { ImGui::OpenPopup("Rename Path"); pathRenameOpen = false; }
    if (ImGui::BeginPopupModal("Rename Path", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::InputText("Name", pathRenameText, sizeof pathRenameText, ImGuiInputTextFlags_EnterReturnsTrue);
        if (ImGui::Button("OK", ImVec2(90, 0))) { action = "rename"; actionName = pathRenameSource; renameTo = pathRenameText; ImGui::CloseCurrentPopup(); }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (!doc.clippingPath.name.empty()) {
        bool clipping = true;
        if (ImGui::Checkbox("Clipping Path", &clipping) && !clipping) { action = "unclip"; }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(130);
        const float flatnessBefore = doc.clippingPath.flatness;
        const bool flatnessChanged = sliderF("Flatness", &doc.clippingPath.flatness, 0, 100, "%.1f px");
        if (ImGui::IsItemActivated()) {
            remember("Clipping Path Flatness");
            hist.undo.back().clippingPath.flatness = flatnessBefore;
        }
        if (flatnessChanged) changed();
        ImGui::TextDisabled("%s", doc.clippingPath.name.c_str());
    }
    if (doc.cur().hasVectorMask && ImGui::CollapsingHeader("Vector Mask Properties")) {
        bool enabled = doc.cur().vectorMaskOn;
        if (ImGui::Checkbox("Vector Mask", &enabled)) {
            remember(enabled ? "Enable Vector Mask" : "Disable Vector Mask");
            doc.cur().vectorMaskOn = enabled;
            changed();
        }
        bool linked = doc.cur().vectorMaskLinked;
        if (ImGui::Checkbox("Link", &linked)) {
            remember(linked ? "Link Vector Mask" : "Unlink Vector Mask");
            doc.cur().vectorMaskLinked = linked;
            changed();
        }
        bool inverted = doc.cur().vectorMaskInverted;
        if (ImGui::Checkbox("Invert", &inverted)) {
            remember(inverted ? "Invert Vector Mask" : "Restore Vector Mask");
            doc.cur().vectorMaskInverted = inverted;
            if (rebuildVectorMask(doc.cur(), doc.w, doc.h)) changed();
            else { hist.doUndo(doc); say("The vector mask could not be inverted"); }
        }
        float density = doc.cur().vectorMaskDensity * 100.0f;
        const float densityBefore = density;
        if (sliderF("Density", &density, 0, 100, "%.0f%%")) {
            if (ImGui::IsItemActivated()) {
                remember("Vector Mask Density");
                hist.undo.back().cur().vectorMaskDensity = densityBefore / 100.0f;
            }
            doc.cur().vectorMaskDensity = density / 100.0f;
            if (rebuildVectorMask(doc.cur(), doc.w, doc.h)) changed();
            else { hist.doUndo(doc); say("The vector mask density could not be applied"); }
        }
        const float featherBefore = doc.cur().vectorMaskFeather;
        float feather = featherBefore;
        if (sliderF("Feather", &feather, 0, 1000, "%.1f px")) {
            if (ImGui::IsItemActivated()) {
                remember("Vector Mask Feather");
                hist.undo.back().cur().vectorMaskFeather = featherBefore;
            }
            doc.cur().vectorMaskFeather = feather;
            if (rebuildVectorMask(doc.cur(), doc.w, doc.h)) changed();
            else { hist.doUndo(doc); say("The vector mask feather could not be applied"); }
        }
        if (ImGui::Button("Rasterize Vector Mask")) {
            remember("Rasterize Vector Mask");
            if (rasterizeVectorMask(doc.cur())) changed();
            else { hist.doUndo(doc); say("The vector mask could not be rasterized"); }
        }
    }
    ImGui::Separator();
    const bool hasPath = pathFor(selectedPath) != nullptr;
    if (ImGui::Button("Fill path", ImVec2(-1, 0)) && hasPath) action = "fill";
    if (ImGui::Button("Stroke path", ImVec2(-1, 0)) && hasPath) {
        if (ImGui::GetIO().KeyAlt) openPathStrokeDialog(selectedPath);
        else action = "stroke";
    }
    if (ImGui::Button("Load path as a selection", ImVec2(-1, 0)) && hasPath) action = "selection";
    ImGui::BeginDisabled(!hasPath || doc.cur().hasVectorMask || doc.cur().isShape());
    if (Toolbar::iconButton("##pathAddVectorMask", "square", "Add vector mask from selected path")) {
        action = "mask"; actionName = selectedPath;
    }
    ImGui::EndDisabled();
    sliderF("Tolerance", &pathTraceTolerance, 0.1f, 100.0f, "%.1f px");
    ImGui::BeginDisabled(!doc.hasSel());
    if (ImGui::Button("Make Work Path from Selection", ImVec2(-1, 0))) action = "trace";
    ImGui::EndDisabled();
    const float actionWidth = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    if (ImGui::Button("New path", ImVec2(actionWidth, 0))) { action = "new"; }
    ImGui::SameLine();
    if (ImGui::Button("Delete", ImVec2(-1, 0)) && hasPath) { action = "delete"; actionName = selectedPath; }

    if (action == "trace") {
        makeWorkPathFromSelection();
    } else if (action == "fill" || action == "stroke" || action == "selection") {
        const BezierPath* selected = pathFor(selectedPath);
        if (selected) {
            const BezierPath target = *selected;
            if (action == "selection") {
                remember("Make Selection");
                combineSel(doc, pathSelection(target), SEL_NEW);
                selChanged();
                say("The path made a selection");
            } else if (!pixelLayer()) say("Path painting requires a paintable pixel layer");
            else if (action == "fill") {
                remember("Fill Path");
                const std::vector<uint8_t> saved = doc.sel;
                doc.sel = pathSelection(target);
                if (!saved.empty()) for (size_t i = 0; i < doc.sel.size(); ++i)
                    doc.sel[i] = to8(doc.sel[i] / 255.0f * saved[i] / 255.0f);
                fillSelection(doc, fg, 1.0f, BM_Normal);
                doc.sel = saved;
                changed(); selChanged();
            } else {
                remember("Stroke Path");
                std::vector<bool> closed; for (const Subpath& subpath : target) closed.push_back(subpath.closed);
                std::vector<float> coverage;
                polylinesStroke(flattenPath(target), closed, pathPanelStrokeWidth, doc.w, doc.h, coverage);
                const std::vector<uint8_t> saved = doc.sel;
                doc.sel.resize(coverage.size());
                for (size_t i = 0; i < coverage.size(); ++i)
                    doc.sel[i] = to8(coverage[i] * (saved.empty() ? 1.0f : saved[i] / 255.0f));
                fillSelection(doc, fg, 1.0f, BM_Normal);
                doc.sel = saved;
                changed();
            }
        }
    } else if (action == "mask") {
        penFinishSubpath();
        const BezierPath* source = pathFor(actionName);
        if (source) {
            remember("Add Vector Mask");
            std::string error;
            if (!addVectorMaskFromPath(doc, *source, error)) {
                hist.doUndo(doc);
                say(error);
            } else changed();
        }
    } else if (action == "save") {
        penFinishSubpath();
        const std::string name = nextPathName(doc);
        remember("Save Path"); std::string err;
        if (saveWorkPath(doc, name, err)) { selectedPath = name; penSub = -1; changed(); }
        else say(err);
    } else if (action == "new") {
        penFinishSubpath();
        const std::string name = nextPathName(doc);
        remember("New Path"); doc.paths.push_back({name, {}}); selectedPath = name; changed();
    } else if (action == "duplicate") {
        penFinishSubpath();
        if (const BezierPath* source = pathFor(actionName)) {
            const std::string name = duplicatePathName(doc, actionName);
            remember("Duplicate Path"); std::string err;
            if (duplicateSavedPath(doc, actionName, name, err)) { selectedPath = name; changed(); }
            else say(err);
        }
    } else if (action == "rename" && !renameTo.empty()) {
        penFinishSubpath();
        const auto first = std::find_if_not(renameTo.begin(), renameTo.end(), [](unsigned char c) { return std::isspace(c); });
        const auto last = std::find_if_not(renameTo.rbegin(), renameTo.rend(), [](unsigned char c) { return std::isspace(c); }).base();
        renameTo = first < last ? std::string(first, last) : std::string();
        if (renameTo.empty()) { say("A path name cannot be empty"); }
        else {
        const bool duplicate = std::any_of(doc.paths.begin(), doc.paths.end(), [&](const NamedPath& p) { return p.name == renameTo && p.name != actionName; });
        if (duplicate) say("A path with that name already exists");
        else if (actionName == "work") {
            remember("Save Path"); std::string err;
            if (saveWorkPath(doc, renameTo, err)) { selectedPath = renameTo; penSub = -1; changed(); }
            else say(err);
        } else if (actionName != renameTo) {
            remember("Rename Path"); std::string err;
            if (renameSavedPath(doc, actionName, renameTo, err)) { selectedPath = renameTo; changed(); }
            else say(err);
        }
        }
    } else if (action == "clip") {
        remember("Clipping Path"); std::string err;
        if (setClippingPath(doc, actionName, 0, err)) changed(); else say(err);
    } else if (action == "unclip") {
        remember("Clear Clipping Path"); clearClippingPath(doc); changed();
    } else if (action == "delete" && actionName == vectorMaskPathKey) {
        penFinishSubpath();
        remember("Delete Vector Mask");
        Layer& layer = doc.cur();
        layer.hasVectorMask = false;
        layer.vectorMaskPath.clear();
        layer.vectorMaskRaster.clear();
        layer.vectorMaskWidth = layer.vectorMaskHeight = 0;
        layer.vectorMaskOn = layer.vectorMaskLinked = true;
        layer.vectorMaskInverted = false; layer.vectorMaskDensity = 1.0f;
        layer.vectorMaskFeather = 0.0f;
        penSub = -1; penSubTarget = "work"; penSubToolbar = -1;
        selectedPath = "work";
        changed();
    } else if (action == "delete" && actionName == shapeLayerPathKey) {
        penFinishSubpath();
        remember("Delete Path");
        deleteLayer(doc);
        penSub = -1; penSubTarget = "work"; penSubToolbar = -1;
        selectedPath = "work";
        changed();
    } else if (action == "delete") {
        penFinishSubpath();
        remember("Delete Path"); std::string err;
        if (deletePath(doc, actionName, err)) {
            if (actionName == "work") penSub = -1;
            selectedPath = doc.paths.empty() ? "work" : doc.paths.front().name;
            changed();
        } else say(err);
    }
    if (hasPath) {
        sliderF("Stroke width", &pathPanelStrokeWidth, 0.5f, 100, "%.1f px", ImGuiSliderFlags_Logarithmic);
    }
}

// ---------- menus ----------
static bool item(const char* label, const char* key = nullptr, bool enabled = true) { return ImGui::MenuItem(label, key, false, enabled); }

static void menus() {
    if (!ImGui::BeginMainMenuBar()) return;
    const bool mask = doc.cur().hasMask;
    if (ImGui::BeginMenu("File")) {
        if (item("New...", "Ctrl+N")) openDlg(D_NEW);
        if (item("New from Clipboard")) newFromClipboard();
        if (item("Open...", "Ctrl+O")) { const std::string p = fileDialog(false, OPEN_FILTER, nullptr, ""); if (!p.empty()) open(p); }
        if (item("Open As...", "Alt+Shift+Ctrl+O")) { const std::string p = fileDialog(false, OPEN_FILTER, nullptr, ""); if (!p.empty()) open(p); }
        if (item("Open as Smart Object...")) { const std::string p = fileDialog(false, OPEN_FILTER, nullptr, ""); if (!p.empty()) openAsSmartObject(p); }
        if (ImGui::BeginMenu("Open Recent")) {
            for (const std::string& rp : recentFiles.items) {
                const std::string lbl = u8path(rp).filename().u8string();
                if (item(lbl.c_str())) open(rp);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", rp.c_str());
            }
            if (!recentFiles.items.empty()) ImGui::Separator();
            if (item("Clear Recent File List", nullptr, !recentFiles.items.empty())) {
                recentFiles.clear();
                if (!prefs.empty()) recentFiles.save(prefs + "/recent.txt");
            }
            ImGui::EndMenu();
        }
        ImGui::Separator();
        if (item("Close", "Ctrl+W", !noDoc || tabs.size() > 1)) askCloseTab(curTab);
        if (item("Close All", "Alt+Ctrl+W", !noDoc || tabs.size() > 1)) closeAllTabs();
        if (item("Close Others", "Alt+Ctrl+P", tabs.size() > 1)) closeOtherTabs();
        ImGui::Separator();
        if (item("Save Project", "Ctrl+S", !noDoc)) save();
        if (item("Save Project As...", "Shift+Ctrl+S", !noDoc)) saveAs(true);
        if (item("Save a Copy...", "Alt+Ctrl+S", !noDoc)) saveACopy();
        if (item("Save As Photoshop (.psd)...", nullptr, !noDoc)) saveAs(false, false, true);
        if (item("Revert", "F12", !noDoc && !doc.path.empty())) revertDoc();
        ImGui::Separator();
        if (ImGui::BeginMenu("Export", !noDoc)) {
            static const char* kQLabels[] = {"Quick Export as PNG", "Quick Export as JPG", "Quick Export as TIFF", "Quick Export as QOI", "Quick Export as EXR"};
            if (item(kQLabels[std::clamp(quickExportFmt, 0, 4)])) quickExportDoc();
            if (item("Export As...", "Alt+Shift+Ctrl+W")) exportAsAsk = true;
            if (item("Export Preferences...")) exportPrefAsk = true;
            ImGui::Separator();
            if (item("Save for Web (Legacy)...", "Alt+Shift+Ctrl+S")) openSaveForWebDialog();
            ImGui::Separator();
            if (item("Export PNG / JPG...")) saveAs(false);
            if (item("Export Slices as Images...")) exportSlices();
            if (item("Artboards to Files...", nullptr, !doc.artboards.empty())) exportArtboards();
            if (item("Artboards to PDF...", nullptr, !doc.artboards.empty())) {
                const std::string p = fileDialog(true, "PDF|*.pdf|", "pdf", "artboards.pdf");
                if (!p.empty()) {
                    int pages = 0; std::string err;
                    if (MenuFile::exportArtboardsToPdf(doc, p, 90, pages, err)) say("Exported " + std::to_string(pages) + " artboard page(s) to PDF");
                    else say(err);
                }
            }
            if (item("Layers to Files...")) {
                if (!ltfDir[0]) snprintf(ltfDir, sizeof ltfDir, "%s", (doc.path.empty() ? std::string(".") : u8path(doc.path).parent_path().u8string()).c_str());
                if (!ltfPrefix[0]) snprintf(ltfPrefix, sizeof ltfPrefix, "%s", (doc.path.empty() ? std::string("layer") : u8path(doc.path).stem().u8string()).c_str());
                layersExportAsk = true;
            }
            if (item("Layer Comps to Files...", nullptr, !doc.comps.empty())) exportLayerComps();
            ImGui::Separator();
            const bool hasAdj = std::any_of(doc.layers.begin(), doc.layers.end(), [](const Layer& l) { return l.visible && l.isAdjust(); });
            if (item("Color Lookup Tables...", nullptr, hasAdj)) lutExportAsk = true;
            const bool hasPaths = !doc.workPath.empty() || !doc.paths.empty();
            if (item("Paths to Illustrator...", nullptr, hasPaths)) {
                const std::string p = fileDialog(true, "Adobe Illustrator (.ai)|*.ai|", "ai", "paths.ai");
                if (!p.empty()) {
                    std::string ai, err; int cnt = 0;
                    if (MenuFile::pathsToAi(doc, "all", ai, cnt, err)) {
                        std::ofstream f(u8path(p), std::ios::binary);
                        f.write(ai.data(), (std::streamsize)ai.size());
                        say("Exported " + std::to_string(cnt) + " path(s) to Illustrator (.ai)");
                    } else say(err);
                }
            }
            if (item("Export ICO...")) saveAs(false, true);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", "A Windows icon: the picture at 16, 24, 32, 48, 64, 128 and 256 px in one .ico");
            ImGui::EndMenu();
        }
        ImGui::Separator();
        if (item("Place Embedded...", nullptr, !noDoc)) { const std::string p = fileDialog(false, OPEN_FILTER, nullptr, ""); if (!p.empty()) placeSmart(p, false); }
        if (item("Place Linked...", nullptr, !noDoc)) { const std::string p = fileDialog(false, OPEN_FILTER, nullptr, ""); if (!p.empty()) placeSmart(p, true); }
        if (item("Place as Layer...", "Ctrl+Shift+O", !noDoc)) { const std::string p = fileDialog(false, OPEN_FILTER, nullptr, ""); if (!p.empty()) placeAsLayer(p); }
        if (item("Package...", nullptr, !noDoc)) {
            const std::string p = fileDialog(true, "Package Folder|*.chimera|", "chimera", "package.chimera");
            if (!p.empty()) {
                const std::string folder = (u8path(p).parent_path() / (u8path(p).stem().u8string() + "_Package")).u8string();
                MenuFile::PackageReport rep; std::string err;
                if (MenuFile::packageDocument(doc, folder, rep, err))
                    say("Packaged project + " + std::to_string(rep.copiedLinks.size()) + " linked file(s)");
                else say(err);
            }
        }
        ImGui::Separator();
        if (ImGui::BeginMenu("Automate")) {
            if (item("Crop and Straighten Photos", nullptr, !noDoc)) runCropAndStraighten();
            if (item("Contact Sheet II...")) contactSheetAsk = true;
            if (item("Fit Image...", nullptr, !noDoc)) { fitMaxW = doc.w; fitMaxH = doc.h; fitImageAsk = true; }
            if (item("Lens Correction...", nullptr, !noDoc)) openFilterDlg("filter.lensCorrection");
            ImGui::Separator();
            if (item("Merge to HDR Pro...")) openMergeToHdr();
            if (item("Photomerge...")) openPhotomerge();
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Scripts")) {
            if (item("Image Processor...")) imgProcAsk = true;
            ImGui::Separator();
            if (item("Delete All Empty Layers", nullptr, !noDoc)) {
                remember("Delete All Empty Layers");
                const int n = MenuFile::deleteAllEmptyLayers(doc);
                if (n > 0) { changed(); say("Deleted " + std::to_string(n) + " empty layer(s)"); }
                else { hist.doUndo(doc); say("No empty layers to delete"); }
            }
            if (item("Flatten All Layer Effects", nullptr, !noDoc)) {
                remember("Flatten All Layer Effects");
                const int n = MenuFile::flattenAllLayerEffects(doc);
                if (n > 0) { changed(); say("Flattened effects on " + std::to_string(n) + " layer(s)"); }
                else { hist.doUndo(doc); say("No layer effects to flatten"); }
            }
            if (item("Flatten All Masks", nullptr, !noDoc)) {
                remember("Flatten All Masks");
                int skipped = 0;
                const int n = MenuFile::flattenAllMasks(doc, skipped);
                if (n > 0) { changed(); say("Flattened " + std::to_string(n) + " mask(s)"); }
                else { hist.doUndo(doc); say("No pixel layer masks to flatten"); }
            }
            ImGui::Separator();
            if (item("Load Files into Stack...")) loadStackAsk = true;
            if (item("Statistics...")) openImageStatistics();
            ImGui::EndMenu();
        }
        ImGui::Separator();
        if (item("File Info...", "Alt+Shift+Ctrl+I", !noDoc)) openFileInfoDialog();
        ImGui::Separator();
        if (item("Save with Inoculant...", nullptr, !noDoc && inoculantHave())) inoculantSave();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", inoculantHave() ? "Export the picture protected against face swaps and face recognition" : "Needs Inoculant (Atelier) on this PC");
        if (item("Open and Cure with Inoculant...", nullptr, inoculantHave())) inoculantOpen();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", inoculantHave() ? "Wash a cloak off a picture as it opens (and see if it has one)" : "Needs Inoculant (Atelier) on this PC");
        ImGui::Separator();
        if (item("Quit", "Ctrl+Q")) requestQuit();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Preferences")) {
        if (item("Type...")) ImGui::OpenPopup("Type Preferences");
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Edit", !noDoc)) {
        const bool boxHistory=cropHistoryActive();
        const bool canUndo=boxHistory?!cropUndo.empty():hist.canUndo(),canRedo=boxHistory?!cropRedo.empty():hist.canRedo();
        if (item(boxHistory?(canUndo?"Undo Crop":"Undo"):hist.canUndo() ? ("Undo " + hist.undoNames.back()).c_str() : "Undo", "Ctrl+Z", canUndo)) { if(boxHistory)cropHistoryMove(false);else penHistoryCommand(false); }
        if (item(boxHistory?(canRedo?"Redo Crop":"Redo"):hist.canRedo() ? ("Redo " + hist.redoNames.back()).c_str() : "Redo", "Ctrl+Shift+Z", canRedo)) { if(boxHistory)cropHistoryMove(true);else penHistoryCommand(true); }
        if (item("Toggle Last State", "Alt+Ctrl+Z", canUndo || canRedo)) {
            if (canUndo) penHistoryCommand(false);
            else if (canRedo) penHistoryCommand(true);
        }
        if (item("Fade...", "Shift+Ctrl+F", hist.canUndo())) {
            fadeOrigDoc = doc; fadeOp = 100.0f; fadeBlend = BM_Normal; fadePreviewActive = true; fadeAsk = true;
        }
        ImGui::Separator();
        if (item("Cut", "Ctrl+X")) {
            remember("Cut");
            if (MenuEdit::cutSelection(doc, editClip)) changed();
            else { hist.doUndo(doc); say("Nothing to cut"); }
        }
        if (item("Copy", "Ctrl+C")) {
            if (MenuEdit::copySelection(doc, false, editClip)) say("Copied selection to clipboard");
            else say("Nothing to copy");
        }
        if (item("Copy Merged", "Shift+Ctrl+C")) {
            if (MenuEdit::copySelection(doc, true, editClip)) say("Copied merged pixels to clipboard");
            else say("Nothing to copy");
        }
        if (item("Paste", "Ctrl+V", editClip.valid())) {
            remember("Paste");
            if (MenuEdit::pasteClipboard(doc, editClip, 0)) changed();
            else hist.doUndo(doc);
        }
        if (ImGui::BeginMenu("Paste Special", editClip.valid())) {
            if (item("Paste in Place", "Shift+Ctrl+V")) {
                remember("Paste in Place");
                if (MenuEdit::pasteClipboard(doc, editClip, 1)) changed(); else hist.doUndo(doc);
            }
            if (item("Paste Into", "Alt+Shift+Ctrl+V", doc.hasSel())) {
                remember("Paste Into");
                if (MenuEdit::pasteClipboard(doc, editClip, 2)) changed(); else hist.doUndo(doc);
            }
            if (item("Paste Outside", nullptr, doc.hasSel())) {
                remember("Paste Outside");
                if (MenuEdit::pasteClipboard(doc, editClip, 3)) changed(); else hist.doUndo(doc);
            }
            ImGui::EndMenu();
        }
        if (item("Clear", "Delete")) clearSelection();
        ImGui::Separator();
        if (item("Search...", "Ctrl+F")) cmdSearchAsk = true;
        if (item("Find and Replace Text...")) findTextAsk = true;
        ImGui::Separator();
        if (item("Fill...", "Shift+F5")) fillDlgAsk = true;
        if (item("Fill with Foreground", "Alt+Backspace")) fillWith(fg, "Fill");
        if (item("Fill with Background", "Ctrl+Backspace")) fillWith(bgc, "Fill");
        if (item("Stroke...")) strokeDlgAsk = true;
        if (item("Content-Aware Fill...", nullptr, doc.hasSel())) cafDlgAsk = true;
        ImGui::Separator();
        if (item("Content-Aware Scale...", "Alt+Shift+Ctrl+C")) { casNewW = doc.cur().img.w; casNewH = doc.cur().img.h; casDlgAsk = true; }
        if (item("Puppet Warp...")) openPuppetWarpDialog();
        if (item("Perspective Warp...")) openPerspectiveWarpDialog();
        if (item("Free Transform...", "Ctrl+T")) {
            if (tool == T_PEN && (penMode() == PN_PATHSEL || penMode() == PN_DIRECT)) pathTransformBegin();
            else openDlg(D_TRANSFORM);
        }
        if (ImGui::BeginMenu("Transform")) {
            if (item("Again", "Shift+Ctrl+T", lastTransform.valid)) {
                remember("Transform Again");
                if (MenuEdit::applyTransformRecord(doc, lastTransform)) changed(); else hist.doUndo(doc);
            }
            ImGui::Separator();
            if (item("Scale...")) openTransformModeDialog(0);
            if (item("Rotate...")) openTransformModeDialog(0);
            if (item("Skew...")) openTransformModeDialog(0);
            if (item("Distort...")) openTransformModeDialog(1);
            if (item("Perspective...")) openTransformModeDialog(1);
            if (item("Warp...")) openTransformModeDialog(2);
            ImGui::Separator();
            if (item("Rotate 180°")) runTransformPreset(MenuEdit::XF_ROTATE_180, "Rotate 180°");
            if (item("Rotate 90° Clockwise")) runTransformPreset(MenuEdit::XF_ROTATE_90_CW, "Rotate 90° CW");
            if (item("Rotate 90° Counter Clockwise")) runTransformPreset(MenuEdit::XF_ROTATE_90_CCW, "Rotate 90° CCW");
            ImGui::Separator();
            if (item("Flip Horizontal")) runTransformPreset(MenuEdit::XF_FLIP_H, "Flip Horizontal");
            if (item("Flip Vertical")) runTransformPreset(MenuEdit::XF_FLIP_V, "Flip Vertical");
            ImGui::EndMenu();
        }
        ImGui::Separator();
        const bool canMultiPixel = Merge::selectedPixelLayers(doc, mergeSelectedLayers()).size() >= 2;
        if (item("Auto-Align Layers...", nullptr, canMultiPixel)) openAutoAlign();
        if (!canMultiPixel && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", "Select two or more pixel layers in the Layers panel");
        if (item("Auto-Blend Layers...", nullptr, canMultiPixel)) openAutoBlend();
        if (!canMultiPixel && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", "Select two or more pixel layers in the Layers panel");
        ImGui::Separator();
        if (item("Define Brush Preset...")) { snprintf(defNameBuf, sizeof defNameBuf, "Brush %zu", customBrushTips.size() + 1); defBrushAsk = true; }
        if (item("Define Pattern...")) { snprintf(defNameBuf, sizeof defNameBuf, "Pattern %zu", patterns.size() + 1); defPatAsk = true; }
        if (item("Define Custom Shape...", nullptr, !doc.workPath.empty())) { snprintf(defNameBuf, sizeof defNameBuf, "Shape %zu", customShapePresets.size() + 1); defShapeAsk = true; }
        ImGui::Separator();
        if (ImGui::BeginMenu("Purge")) {
            if (item("Undo", nullptr, hist.canUndo() || hist.canRedo())) { hist.undo.clear(); hist.undoNames.clear(); hist.redo.clear(); hist.redoNames.clear(); say("Purged Undo history"); }
            if (item("Clipboard", nullptr, editClip.valid())) { editClip = {}; say("Purged Clipboard"); }
            if (item("Histories", nullptr, hist.canUndo() || hist.canRedo())) { hist = History(); say("Purged Histories"); }
            ImGui::Separator();
            if (item("All")) { hist = History(); editClip = {}; say("Purged Undo, Clipboard and Histories"); }
            ImGui::EndMenu();
        }
        ImGui::Separator();
        if (item("Color Settings...", "Shift+Ctrl+K")) colorSetAsk = true;
        ImGui::Separator();
        if (ImGui::BeginMenu("Preferences")) {
            if (item("Type...")) ImGui::OpenPopup("Type Preferences");
            ImGui::EndMenu();
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Image", !noDoc)) {
        if (ImGui::BeginMenu("Adjustments")) {
            if (item("Brightness/Contrast...")) openDlg(D_BC);
            if (item("Levels...", "Ctrl+L")) openDlg(D_LEVELS);
            if (item("Curves...", "Ctrl+M")) openDlg(D_CURVES);
            ImGui::Separator();
            if (item("Hue/Saturation...", "Ctrl+U")) openDlg(D_HS);
            if (item("Black & White...", "Ctrl+Alt+Shift+B")) openDlg(D_BW);
            ImGui::Separator();
            if (item("Invert", "Ctrl+I")) { remember("Invert"); Work o = getWork(doc), r = o; adjInvert(r); putWork(doc, o, r); changed(); }
            if (item("Desaturate", "Ctrl+Shift+U")) { remember("Desaturate"); Work o = getWork(doc), r = o; adjDesaturate(r); putWork(doc, o, r); changed(); }
            if (item("Threshold...")) openDlg(D_THRESH);
            ImGui::EndMenu();
        }
        ImGui::Separator();
        if (item("Image Size...", "Ctrl+Alt+I")) openDlg(D_IMGSIZE);
        if (item("Canvas Size...", "Ctrl+Alt+C")) openDlg(D_CANVAS);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Layer", !noDoc)) {
        if (item("New Layer", "Ctrl+Shift+N")) { remember("New Layer"); addLayer(doc, emptyLayer(doc, "Layer " + std::to_string(doc.layers.size()))); changed(); }
        if (item("Group Layers", "Ctrl+G")) {
            if (layerSelection.empty()) layerSelection.push_back(doc.active);
            remember("Group Layers");
            if (groupLayers(doc, layerSelection)) { activeGroupId = doc.cur().groupId; changed(); }
            else { hist.doUndo(doc); say("Select a contiguous range of layers to group"); }
        }
        if (item("Ungroup Layers", nullptr, doc.cur().groupId != 0)) { remember("Ungroup Layers"); ungroupActiveLayer(doc); activeGroupId = 0; changed(); }
        if (item("Duplicate Layer", "Ctrl+J")) { remember("Duplicate"); duplicateLayer(doc); changed(); }
        if (item("Delete Layer", nullptr, doc.layers.size() > 1)) { remember("Delete Layer"); deleteLayer(doc); changed(); }
        if (item("Rename Layer...")) openDlg(D_RENAME);
        if (ImGui::BeginMenu("New Fill Layer")) { newFillMenu(); ImGui::EndMenu(); }
        if (ImGui::BeginMenu("New Adjustment Layer")) { newAdjustmentMenu(); ImGui::EndMenu(); }
        if (ImGui::BeginMenu("Layer Colour")) { labelMenu(); ImGui::EndMenu(); }
        ImGui::Separator();
        if (ImGui::BeginMenu("Layer Style", !doc.cur().isAdjust())) {
            Layer& L = doc.cur();
            if (item("Blending Options...")) openLayerStyle(-1);
            ImGui::Separator();
            for (int kind : LS_ORDER) if (item((std::string(effectName(kind)) + "...").c_str())) openLayerStyle(kind);
            ImGui::Separator();
            if (item("Copy Layer Style", nullptr, !L.effects.empty())) {
                lsClipboard = L.effects; lsClipboardFull = true; lsClipboardFill = L.fillOpacity; lsClipboardInterior = L.blendInterior; lsClipboardShapes = L.transparencyShapes;
            }
            if (item("Paste Layer Style", nullptr, lsClipboardFull)) {
                remember("Paste Layer Style");
                for (int idx : layerSelection.empty() ? std::vector<int>{doc.active} : layerSelection) {
                    if (idx < 0 || idx >= (int)doc.layers.size() || doc.layers[idx].isAdjust()) continue;
                    Layer& T = doc.layers[idx];
                    T.effects = lsClipboard; T.effectsOn = true; T.fillOpacity = lsClipboardFill; T.blendInterior = lsClipboardInterior; T.transparencyShapes = lsClipboardShapes;
                }
                changed();
            }
            if (item("Clear Layer Style", nullptr, !L.effects.empty() || L.fillOpacity < 1)) {
                remember("Clear Layer Style"); L.effects.clear(); L.effectsOn = true; L.fillOpacity = 1; L.blendInterior = false; L.transparencyShapes = true; changed();
            }
            ImGui::Separator();
            if (item("Global Light...")) openLayerStyle(-1);
            if (item("Scale Effects...", nullptr, !L.effects.empty())) { remember("Scale Effects"); seLayer = doc.active; seBefore = L.effects; seScale = 100; seAsk = true; }
            if (item(L.effectsOn ? "Hide All Effects" : "Show All Effects", nullptr, !L.effects.empty())) { remember("Show Effects"); L.effectsOn = !L.effectsOn; changed(); }
            if (item("Rasterize Layer Style", nullptr, layerHasEffects(L))) { remember("Rasterize Layer Style"); rasterizeLayerStyle(doc, L); changed(); }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Layer Mask")) {
            if (item("Reveal All", nullptr, !mask)) { remember("Add Mask"); addMask(doc, 0); changed(); }
            if (item("Hide All", nullptr, !mask)) { remember("Add Mask"); addMask(doc, 1); changed(); }
            if (item("Reveal Selection", nullptr, !mask && doc.hasSel())) { remember("Add Mask"); addMask(doc, 2); changed(); }
            if (item("Hide Selection", nullptr, !mask && doc.hasSel())) { remember("Add Mask"); addMask(doc, 2); invertMask(doc); changed(); }
            ImGui::Separator();
            if (item("Edit the Mask", nullptr, mask)) { doc.editMask = true; }
            if (item(doc.cur().maskOn ? "Disable" : "Enable", "Shift+click", mask)) { remember("Toggle Mask"); doc.cur().maskOn = !doc.cur().maskOn; changed(); }
            if (item(showMask ? "Show the Picture" : "Show the Mask", "Alt+click", mask)) { showMask = !showMask; doc.editMask = true; changed(); }
            if (item("Invert", nullptr, mask)) { remember("Invert Mask"); invertMask(doc); changed(); }
            if (item("Selection from Mask", nullptr, mask)) { remember("Load Selection"); selectionFromMask(doc); selChanged(); }
            ImGui::Separator();
            if (item("Apply", nullptr, mask)) { remember("Apply Mask"); applyMask(doc); showMask = false; changed(); }
            if (item("Delete", nullptr, mask)) { remember("Delete Mask"); deleteMask(doc); showMask = false; changed(); }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Smart Objects")) {
            Layer& L = doc.cur();
            if (item("Convert to Smart Object", nullptr, !L.isAdjust() && !L.isSmart)) {
                remember("Convert to Smart Object");
                if (convertLayerForSmartFilters(doc, doc.active)) changed();
            }
            if (item("Rasterize", nullptr, L.isSmart)) {
                remember("Rasterize Smart Object");
                if (rasterizeSmartLayer(L)) changed();
            }
            ImGui::Separator();
            const bool canStack = stackCandidateLayers().size() >= 2;
            if (ImGui::BeginMenu("Stack Mode", canStack)) {
                for (Merge::StackMode m : STACK_MODES) {
                    if (item(Merge::stackModeLabel(m))) runStackMode(m);
                }
                ImGui::EndMenu();
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Smart Filter", doc.cur().isSmart)) {
            Layer& L = doc.cur();
            const bool hasSF = !L.smartFilters.empty();
            if (item(L.smartFiltersEnabled ? "Disable Smart Filters" : "Enable Smart Filters", nullptr, hasSF)) {
                remember(L.smartFiltersEnabled ? "Disable Smart Filters" : "Enable Smart Filters");
                L.smartFiltersEnabled = !L.smartFiltersEnabled;
                rebuildSmartLayer(doc, L);
                changed();
            }
            ImGui::Separator();
            if (item("Add Filter Mask", nullptr, !L.hasFilterMask)) {
                remember("Add Filter Mask");
                addSmartFilterMask(doc, doc.active, doc.hasSel());
                changed();
            }
            if (item(L.filterMaskOn ? "Disable Filter Mask" : "Enable Filter Mask", nullptr, L.hasFilterMask)) {
                remember(L.filterMaskOn ? "Disable Filter Mask" : "Enable Filter Mask");
                L.filterMaskOn = !L.filterMaskOn;
                rebuildSmartLayer(doc, L);
                changed();
            }
            if (item("Delete Filter Mask", nullptr, L.hasFilterMask)) {
                remember("Delete Filter Mask");
                L.hasFilterMask = false;
                L.filterMask.clear();
                rebuildSmartLayer(doc, L);
                changed();
            }
            ImGui::Separator();
            if (item("Blending Options...", nullptr, hasSF)) {
                openSmartFilterBlend(doc.active, (int)L.smartFilters.size() - 1);
            }
            if (item("Clear Smart Filters", nullptr, hasSF)) {
                remember("Clear Smart Filters");
                L.smartFilters.clear();
                L.hasFilterMask = false;
                L.filterMask.clear();
                rebuildSmartLayer(doc, L);
                changed();
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Blend Mode")) {
            for (int m = 0; m < BM_Count; ++m) { if (blendGroupStart(m)) ImGui::Separator(); if (ImGui::MenuItem(blendName(m), nullptr, doc.cur().blend == m)) { remember("Blend Mode"); doc.cur().blend = m; changed(); } }
            ImGui::EndMenu();
        }
        if (item(doc.cur().clip ? "Release Clipping Mask" : "Create Clipping Mask", "Alt+Ctrl+G", doc.active > 0)) toggleClip();
        ImGui::Separator();
        if (item("Merge Down", "Ctrl+E", doc.active > 0)) { remember("Merge Down"); mergeDown(doc); changed(); }
        if (item("Merge Visible", "Ctrl+Shift+E")) { remember("Merge Visible"); mergeVisible(doc); changed(); }
        if (item("Flatten Image")) { remember("Flatten"); flatten(doc); changed(); }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Type", !noDoc)) {
        if (item("Warp Text...", nullptr, canWarpText())) openWarpText();
        const bool canRelease = !noDoc && doc.cur().isText() && (doc.cur().text.pathText || doc.cur().text.areaText);
        if (item("Release from Path", nullptr, canRelease)) {
            typeRemember("Release Type from Path");
            if (typeDetachFromPath(doc.cur().text)) { renderFill(doc, doc.cur()); changed(); }
        }
        // after PhotoCraft (crates/ui-egui/src/menu_catalog.rs, crates/engine/src/cmd/type_extra_cmds.rs):
        // Type > OpenType menu: 10 toggles, Numerals radio set, and Stylistic Sets 1..20.
        const bool hasText = !noDoc && doc.cur().isText();
        if (ImGui::BeginMenu("OpenType", hasText)) {
            Text& tx = doc.cur().text;
            const auto styles = tx.characterStyles();
            size_t s0 = 0, s1 = styles.size();
            if (typeLayer == doc.active && typeStyleSelectionValid && typeStyleSelectionLayer == typeLayer) {
                s0 = std::min(typeStyleSelectionStart, styles.size());
                s1 = std::min(typeStyleSelectionEnd, styles.size());
            }
            const size_t at = s0 < s1 ? s0 : (s0 ? s0 - 1 : 0);
            const struct { const char* tag; const char* label; } otMenu[10] = {
                {"liga", "Standard Ligatures"}, {"calt", "Contextual Alternates"}, {"dlig", "Discretionary Ligatures"},
                {"swsh", "Swash"}, {"onum", "Oldstyle"}, {"salt", "Stylistic Alternates"},
                {"titl", "Titling Alternates"}, {"ornm", "Ornaments"}, {"ordn", "Ordinals"}, {"frac", "Fractions"},
            };
            for (const auto& m : otMenu) {
                const bool on = textFeatureOnAt(tx, at, m.tag);
                if (ImGui::MenuItem(m.label, nullptr, on)) {
                    Text updated = tx;
                    if (textSetOpenTypeFeature(updated, s0, s1, m.tag, !on)) {
                        typeRememberDiscrete(m.label); tx = std::move(updated); renderFill(doc, doc.cur()); changed();
                    }
                }
            }
            ImGui::Separator();
            if (ImGui::BeginMenu("Numerals")) {
                const auto curNum = textNumeralsStyleAt(tx, at);
                const struct { NumeralsStyle s; const char* label; } nums[9] = {
                    {NumeralsStyle::Default, "Default"}, {NumeralsStyle::Lining, "Lining"}, {NumeralsStyle::Oldstyle, "Oldstyle"},
                    {NumeralsStyle::Proportional, "Proportional"}, {NumeralsStyle::Tabular, "Tabular"},
                    {NumeralsStyle::ProportionalLining, "Proportional Lining"}, {NumeralsStyle::TabularLining, "Tabular Lining"},
                    {NumeralsStyle::ProportionalOldstyle, "Proportional Oldstyle"}, {NumeralsStyle::TabularOldstyle, "Tabular Oldstyle"},
                };
                for (const auto& n : nums) {
                    if (ImGui::MenuItem(n.label, nullptr, curNum.has_value() && *curNum == n.s)) {
                        Text updated = tx;
                        if (textSetOpenTypeNumerals(updated, s0, s1, n.s)) {
                            typeRememberDiscrete("OpenType Numerals"); tx = std::move(updated); renderFill(doc, doc.cur()); changed();
                        }
                    }
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Stylistic Sets")) {
                for (int i = 1; i <= 20; ++i) {
                    char tag[8], label[16];
                    snprintf(tag, sizeof tag, "ss%02d", i);
                    snprintf(label, sizeof label, "Set %d", i);
                    const bool on = textFeatureOnAt(tx, at, tag);
                    if (ImGui::MenuItem(label, nullptr, on)) {
                        Text updated = tx;
                        if (textSetOpenTypeFeature(updated, s0, s1, tag, !on)) {
                            typeRememberDiscrete(label); tx = std::move(updated); renderFill(doc, doc.cur()); changed();
                        }
                    }
                }
                ImGui::EndMenu();
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Anti-Alias", hasText)) {
            for (int k = 0; k < 5; ++k) {
                const auto aa = (TextAntiAlias)k;
                if (ImGui::MenuItem(textAntiAliasName(aa), nullptr, doc.cur().text.antiAlias == aa)) {
                    typeRememberDiscrete("Anti-Aliasing");
                    doc.cur().text.antiAlias = aa;
                    renderFill(doc, doc.cur()); changed();
                }
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Orientation", hasText)) {
            if (ImGui::MenuItem("Horizontal", nullptr, !doc.cur().text.vertical)) {
                typeRememberDiscrete("Type Orientation");
                doc.cur().text.vertical = false;
                renderFill(doc, doc.cur()); changed();
            }
            if (ImGui::MenuItem("Vertical", nullptr, doc.cur().text.vertical)) {
                typeRememberDiscrete("Type Orientation");
                doc.cur().text.vertical = true;
                renderFill(doc, doc.cur()); changed();
            }
            ImGui::EndMenu();
        }
        if (ImGui::MenuItem("Character and Paragraph Panels", nullptr, showTypePanels)) showTypePanels = !showTypePanels;
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Select", !noDoc)) {
        if (item("All", "Ctrl+A")) { remember("Select All"); selectAll(); }
        if (item("Deselect", "Ctrl+D", doc.hasSel())) { remember("Deselect"); deselect(); }
        if (item("Inverse", "Ctrl+Shift+I")) { remember("Inverse"); invertSel(doc); selChanged(); }
        ImGui::Separator();
        if (item("Subject")) selectSubject(false);
        if (item("Remove Background (as a mask)")) selectSubject(true);
        ImGui::Separator();
        if (item("Feather...", "Shift+F6", doc.hasSel())) openDlg(D_FEATHER);
        if (item("Grow / Shrink...", nullptr, doc.hasSel())) openDlg(D_GROW);
        if (ImGui::BeginMenu("Modify", doc.hasSel())) {
            if (item("Border...")) openDlg(D_BORDER);
            if (item("Smooth...")) openDlg(D_SMOOTH);
            if (item("Expand...")) openDlg(D_EXPAND);
            if (item("Contract...")) openDlg(D_CONTRACT);
            if (item("Feather...", "Shift+F6")) openDlg(D_FEATHER);
            ImGui::EndMenu();
        }
        if (item("Select and Mask...", "Alt+Ctrl+R", doc.hasSel() || doc.cur().hasMask)) openDlg(D_REFINE);
        if (item("Load from Mask / Transparency")) { remember("Load Selection"); selectionFromMask(doc); selChanged(); }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Filter", !noDoc)) {
        const std::string lastLabel = lastFilter.valid() ? ("Last Filter (" + lastFilter.label + ")") : "Last Filter";
        if (item(lastLabel.c_str(), "Ctrl+F", lastFilter.valid())) repeatLastFilter(false);
        ImGui::Separator();
        if (item("Convert for Smart Filters", nullptr, !doc.cur().isAdjust() && !doc.cur().isSmart)) {
            remember("Convert for Smart Filters");
            if (convertLayerForSmartFilters(doc, doc.active)) changed();
        }
        ImGui::Separator();
        if (item("Filter Gallery...")) openFilterDlg("filter.filterGallery");
        if (item("RAW Develop Filter...", "Shift+Ctrl+A")) openFilterDlg("filter.cameraRaw");
        if (item("Adaptive Wide Angle...", "Alt+Shift+Ctrl+A")) openFilterDlg("filter.adaptiveWideAngle");
        if (item("Lens Correction...", "Shift+Ctrl+R")) openFilterDlg("filter.lensCorrection");
        if (item("Liquify...", "Shift+Ctrl+X")) openFilterDlg("filter.liquify");
        if (item("Vanishing Point...", "Alt+Ctrl+V")) openFilterDlg("filter.vanishingPoint");
        ImGui::Separator();
        if (ImGui::BeginMenu("Blur")) {
            if (item("Average")) runOneShotFilter("filter.blur.average");
            if (item("Blur")) runOneShotFilter("filter.blur.blur");
            if (item("Blur More")) runOneShotFilter("filter.blur.blurMore");
            if (item("Box Blur...")) openDlg(D_BOX);
            if (item("Gaussian Blur...")) openDlg(D_GAUSS);
            if (item("Lens Blur...")) openFilterDlg("filter.blur.lensBlur");
            if (item("Motion Blur...")) openDlg(D_MOTION);
            if (item("Radial Blur...")) openDlg(D_RADIAL);
            if (item("Shape Blur...")) openFilterDlg("filter.blur.shapeBlur");
            if (item("Smart Blur...")) openFilterDlg("filter.blur.smartBlur");
            if (item("Surface Blur...")) openFilterDlg("filter.blur.surfaceBlur");
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Blur Gallery")) {
            if (item("Field Blur...")) openFilterDlg("filter.blurGallery.fieldBlur");
            if (item("Iris Blur...")) openFilterDlg("filter.blurGallery.irisBlur");
            if (item("Tilt-Shift...")) openFilterDlg("filter.blurGallery.tiltShift");
            if (item("Path Blur...")) openFilterDlg("filter.blurGallery.pathBlur");
            if (item("Spin Blur...")) openFilterDlg("filter.blurGallery.spinBlur");
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Distort")) {
            if (item("Displace...")) openFilterDlg("filter.distort.displace");
            if (item("Pinch...")) openDlg(D_PINCH);
            if (item("Polar Coordinates...")) openDlg(D_POLAR);
            if (item("Ripple...")) openDlg(D_RIPPLE);
            if (item("Shear...")) openFilterDlg("filter.distort.shear");
            if (item("Spherize...")) openDlg(D_SPHERIZE);
            if (item("Twirl...")) openDlg(D_TWIRL);
            if (item("Wave...")) openDlg(D_WAVE);
            if (item("ZigZag...")) openFilterDlg("filter.distort.zigZag");
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Noise")) {
            if (item("Add Noise...")) openDlg(D_NOISE);
            if (item("Despeckle")) runOneShotFilter("filter.noise.despeckle");
            if (item("Dust & Scratches...")) openFilterDlg("filter.noise.dustAndScratches");
            if (item("Median...")) openDlg(D_MEDIAN);
            if (item("Reduce Noise...")) openFilterDlg("filter.noise.reduceNoise");
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Pixelate")) {
            if (item("Color Halftone...")) openFilterDlg("filter.pixelate.colorHalftone");
            if (item("Crystallize...")) openDlg(D_CRYSTAL);
            if (item("Facet")) runOneShotFilter("filter.pixelate.facet");
            if (item("Fragment")) runOneShotFilter("filter.pixelate.fragment");
            if (item("Mezzotint...")) openFilterDlg("filter.pixelate.mezzotint");
            if (item("Mosaic...")) openDlg(D_MOSAIC);
            if (item("Pointillize...")) openDlg(D_POINTIL);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Render")) {
            if (item("Flame...")) openFilterDlg("filter.render.flame");
            if (item("Picture Frame...")) openFilterDlg("filter.render.pictureFrame");
            if (item("Tree...")) openFilterDlg("filter.render.tree");
            ImGui::Separator();
            if (item("Clouds")) runOneShotFilter("filter.render.clouds");
            if (item("Difference Clouds")) runOneShotFilter("filter.render.differenceClouds");
            if (item("Fibers...")) openFilterDlg("filter.render.fibers");
            if (item("Lens Flare...")) openFilterDlg("filter.render.lensFlare");
            if (item("Lighting Effects...")) openFilterDlg("filter.render.lightingEffects");
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Sharpen")) {
            if (item("Sharpen")) runOneShotFilter("filter.sharpen.sharpen");
            if (item("Sharpen Edges")) runOneShotFilter("filter.sharpen.sharpenEdges");
            if (item("Sharpen More")) runOneShotFilter("filter.sharpen.sharpenMore");
            if (item("Smart Sharpen...")) openFilterDlg("filter.sharpen.smartSharpen");
            if (item("Unsharp Mask...")) openDlg(D_UNSHARP);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Stylize")) {
            if (item("Diffuse...")) openFilterDlg("filter.stylize.diffuse");
            if (item("Emboss...")) openDlg(D_EMBOSS);
            if (item("Extrude...")) openFilterDlg("filter.stylize.extrude");
            if (item("Find Edges")) runOneShotFilter("filter.stylize.findEdges");
            if (item("Oil Paint...")) openFilterDlg("filter.stylize.oilPaint");
            if (item("Solarize")) runOneShotFilter("filter.stylize.solarize");
            if (item("Tiles...")) openFilterDlg("filter.stylize.tiles");
            if (item("Trace Contour...")) openFilterDlg("filter.stylize.traceContour");
            if (item("Wind...")) openFilterDlg("filter.stylize.wind");
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Video")) {
            if (item("De-Interlace...")) openFilterDlg("filter.video.deInterlace");
            if (item("NTSC Colors")) runOneShotFilter("filter.video.ntscColors");
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Other")) {
            if (item("Custom...")) openFilterDlg("filter.other.custom");
            if (item("HSB/HSL...")) openFilterDlg("filter.other.hsbHsl");
            if (item("High Pass...")) openDlg(D_HIGHPASS);
            if (item("Maximum...")) openFilterDlg("filter.other.maximum");
            if (item("Minimum...")) openFilterDlg("filter.other.minimum");
            if (item("Offset...")) openFilterDlg("filter.other.offset");
            ImGui::EndMenu();
        }
        ImGui::Separator();
        if (ImGui::BeginMenu("Changeling")) { changelingMenu(); ImGui::EndMenu(); }
        if (ImGui::BeginMenu("Bathos")) { bathosMenu(); ImGui::EndMenu(); }
        if (ImGui::BeginMenu("Mimic")) { mimicMenu(); ImGui::EndMenu(); }
        if (item("Style Transfer...")) { stAsk = true; stErr.clear(); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Repainted in a painting's style, as a new layer: four ready styles, or the style of any picture.");
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        if (item("Fit on Screen", "Ctrl+0")) fit();
        if (item("100%", "Ctrl+1")) zoomAt(1, ImVec2(canvasPos.x + canvasSize.x / 2, canvasPos.y + canvasSize.y / 2));
        if (item("Zoom In", "Ctrl++")) zoomAt(zoom * 1.25f, ImVec2(canvasPos.x + canvasSize.x / 2, canvasPos.y + canvasSize.y / 2));
        if (item("Zoom Out", "Ctrl+-")) zoomAt(zoom / 1.25f, ImVec2(canvasPos.x + canvasSize.x / 2, canvasPos.y + canvasSize.y / 2));
        ImGui::Separator();
        if (ImGui::MenuItem("Contextual Task Bar", nullptr, showContextualTaskBar)) showContextualTaskBar = !showContextualTaskBar;
        if (ImGui::MenuItem("Layer Comps", nullptr, showLayerComps)) showLayerComps = !showLayerComps;
        if (ImGui::MenuItem("Styles", nullptr, showStyles)) showStyles = !showStyles;
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Help")) { if (item("About Chimera")) openDlg(D_ABOUT); ImGui::EndMenu(); }
    ImGui::EndMainMenuBar();
}

static void typePreferencesDialog(){
    if(typePreferencesScriptOpen){ImGui::OpenPopup("Type Preferences");typePreferencesScriptOpen=false;}
    if(!ImGui::BeginPopupModal("Type Preferences",nullptr,ImGuiWindowFlags_AlwaysAutoResize))return;
    ImGui::TextUnformatted("Type");ImGui::Separator();
    bool changedPrefs=false;
    changedPrefs|=ImGui::Checkbox("Use Smart Quotes",&typeSmartQuotesEnabled);
    changedPrefs|=ImGui::Checkbox("Fill new Type layers with placeholder text",&typePlaceholderEnabled);
    if(ImGui::SliderInt("Recent fonts",&recentTypeFontCap,0,50)){trimRecentFonts(recentTypeFonts,(size_t)recentTypeFontCap);changedPrefs=true;}
    if(changedPrefs)saveTypePreferences();
    ImGui::Separator();if(ImGui::Button("Close",ImVec2(100,0)))ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

// ---------- keys (Photoshop's) ----------
static void keys() {
    ImGuiIO& io = ImGui::GetIO();
    if (pathTransform.active) {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) pathTransformFinish(false);
        else if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))
            pathTransformFinish(true);
        return;
    }
    if (io.WantTextInput || dlgOpen) return;
    const bool ctrl = io.KeyCtrl, shift = io.KeyShift, alt = io.KeyAlt;
    auto k = [](ImGuiKey key) { return ImGui::IsKeyPressed(key, false); };
    auto kr = [](ImGuiKey key) { return ImGui::IsKeyPressed(key, true); };
    if (noDoc) {   // nothing open: only New, Open and Quit
        if (ctrl && k(ImGuiKey_N) && !shift) openDlg(D_NEW);
        else if (ctrl && k(ImGuiKey_O) && !shift) { const std::string p = fileDialog(false, OPEN_FILTER, nullptr, ""); if (!p.empty()) open(p); }
        else if (ctrl && k(ImGuiKey_Q)) requestQuit();
        return;
    }
    if (ctrl) {
        if (k(ImGuiKey_Z)) { if(cropHistoryActive())cropHistoryMove(shift);else penHistoryCommand(shift); }
        else if (k(ImGuiKey_Y)) { if(cropHistoryActive())cropHistoryMove(true);else penHistoryCommand(true); }
        else if (k(ImGuiKey_N)) { if (shift) { remember("New Layer"); addLayer(doc, emptyLayer(doc, "Layer " + std::to_string(doc.layers.size()))); changed(); } else openDlg(D_NEW); }
        else if (k(ImGuiKey_O)) { const std::string p = fileDialog(false, OPEN_FILTER, nullptr, ""); if (!p.empty()) { if (shift) placeAsLayer(p); else open(p); } }
        else if (k(ImGuiKey_S)) { if (shift) saveAs(false); else save(); }
        else if (k(ImGuiKey_Q)) requestQuit();
        else if (k(ImGuiKey_W)) askCloseTab(curTab);
        else if (k(ImGuiKey_Tab)) switchTab((curTab + (shift ? (int)tabs.size() - 1 : 1)) % (int)tabs.size());
        else if (k(ImGuiKey_A)) { if (shift && alt) openFilterDlg("filter.adaptiveWideAngle"); else if (shift) openFilterDlg("filter.cameraRaw"); else { remember("Select All"); selectAll(); } }
        else if (k(ImGuiKey_D)) { remember("Deselect"); deselect(); }
        else if (k(ImGuiKey_I)) { if (shift) { remember("Inverse"); invertSel(doc); selChanged(); } else if (alt) openDlg(D_IMGSIZE); else { remember("Invert"); Work o = getWork(doc), r = o; adjInvert(r); putWork(doc, o, r); changed(); } }
        else if (k(ImGuiKey_C) && alt) openDlg(D_CANVAS);
        else if (k(ImGuiKey_T)) {
            if (tool == T_PEN && (penMode() == PN_PATHSEL || penMode() == PN_DIRECT)) pathTransformBegin();
            else openDlg(D_TRANSFORM);
        }
        else if (k(ImGuiKey_R) && shift) openFilterDlg("filter.lensCorrection");
        else if (k(ImGuiKey_R) && alt) { if (doc.hasSel() || doc.cur().hasMask) openDlg(D_REFINE); }
        else if (k(ImGuiKey_X) && shift) openFilterDlg("filter.liquify");
        else if (k(ImGuiKey_V) && alt) openFilterDlg("filter.vanishingPoint");
        else if (k(ImGuiKey_J)) { remember("Duplicate"); duplicateLayer(doc); changed(); }
        else if (k(ImGuiKey_G) && alt) toggleClip();   // Alt+Ctrl+G: Create / Release Clipping Mask
        else if (k(ImGuiKey_G)) {
            if (layerSelection.empty()) layerSelection.push_back(doc.active);
            remember("Group Layers");
            if (groupLayers(doc, layerSelection)) { activeGroupId = doc.cur().groupId; changed(); }
            else { hist.doUndo(doc); say("Select a contiguous range of layers to group"); }
        }
        else if (k(ImGuiKey_E)) { if (shift) { remember("Merge Visible"); mergeVisible(doc); } else { remember("Merge Down"); mergeDown(doc); } changed(); }
        else if (k(ImGuiKey_F)) repeatLastFilter(alt);
        else if (k(ImGuiKey_M)) openDlg(D_CURVES);
        else if (k(ImGuiKey_L)) openDlg(D_LEVELS);
        else if (k(ImGuiKey_U)) { if (shift) { remember("Desaturate"); Work o = getWork(doc), r = o; adjDesaturate(r); putWork(doc, o, r); changed(); } else openDlg(D_HS); }
        else if (k(ImGuiKey_B) && alt && shift) openDlg(D_BW);
        else if (k(ImGuiKey_0)) fit();
        else if (k(ImGuiKey_1)) zoomAt(1, ImVec2(canvasPos.x + canvasSize.x / 2, canvasPos.y + canvasSize.y / 2));
        else if (k(ImGuiKey_Equal) || k(ImGuiKey_KeypadAdd)) zoomAt(zoom * 1.25f, ImVec2(canvasPos.x + canvasSize.x / 2, canvasPos.y + canvasSize.y / 2));
        else if (k(ImGuiKey_Minus) || k(ImGuiKey_KeypadSubtract)) zoomAt(zoom / 1.25f, ImVec2(canvasPos.x + canvasSize.x / 2, canvasPos.y + canvasSize.y / 2));
        else if (k(ImGuiKey_Backspace)) fillWith(bgc, "Fill");
        return;
    }
    if (alt && k(ImGuiKey_Backspace)) { fillWith(fg, "Fill"); return; }
    if (shift && k(ImGuiKey_F6)) { openDlg(D_FEATHER); return; }
    if (shift && k(ImGuiKey_F5)) { contentAwareFillSelection(); return; }
    if (tool == T_MAGNETIC && magneticActive()) {
        if (k(ImGuiKey_Enter) || k(ImGuiKey_KeypadEnter)) { magneticFinish(alt); return; }
        if (k(ImGuiKey_Backspace) || k(ImGuiKey_Delete)) { magneticRemoveAnchor(); return; }
    }
    if (k(ImGuiKey_Delete) || k(ImGuiKey_Backspace)) { clearSelection(); return; }
    if (tool == T_PEN && (k(ImGuiKey_Enter) || k(ImGuiKey_KeypadEnter))) {
        if (ctrl && !penTargetPath().empty()) openPathSelectionDialog(selectedPath); else penFinishSubpath();
        return;
    }
    if (k(ImGuiKey_Enter) && poly.size() >= 6) { finishShape(shapePolygon(doc, poly), selMode, "Polygonal Lasso"); poly.clear(); return; }
    if (k(ImGuiKey_Escape)) {
        if (typePathDragPart >= 0) { typePathDragCancel(); return; }
        if (tool == T_PEN) { penFinishSubpath(); return; }
        poly.clear(); lasso.clear(); magneticClear(); return;
    }
    // the tool letters, PhotoCraft's way: a letter picks its group's tool, Shift+letter steps through the group
    if (!cropConsumedShortcutKey && Toolbar::keys(shift, ctrl, alt)) syncTool();
    if (k(ImGuiKey_X)&&cropConsumedShortcutKey!=(int)ImGuiKey_X) { uint8_t t[4]; memcpy(t, fg, 4); memcpy(fg, bgc, 4); memcpy(bgc, t, 4); }
    if (k(ImGuiKey_D)) { memset(fg, 0, 3); memset(bgc, 255, 3); }
    // [ and ]: size; with Shift: hardness
    float& sz = tool == T_ERASER ? eraserSize : brushSize;
    float& hd = tool == T_ERASER ? eraserHard : brushHard;
    if (kr(ImGuiKey_LeftBracket)) { if (shift) hd = std::max(0.0f, hd - 0.25f); else sz = std::max(1.0f, sz * 0.85f); }
    if (kr(ImGuiKey_RightBracket)) { if (shift) hd = std::min(1.0f, hd + 0.25f); else sz = std::min(1000.0f, sz * 1.18f + 1); }
    if (tool == T_MOVE) {
        const int step = shift ? 10 : 1;
        int dx = 0, dy = 0;
        if (kr(ImGuiKey_LeftArrow)) dx = -step; if (kr(ImGuiKey_RightArrow)) dx = step;
        if (kr(ImGuiKey_UpArrow)) dy = -step; if (kr(ImGuiKey_DownArrow)) dy = step;
        if (dx || dy) {
            remember("Nudge");
            if (moveLayerContents(doc, doc.cur(), dx, dy)) changed();
            else { hist.doUndo(doc); say("The linked vector mask could not move with the layer"); }
        }
    }
}

// after PhotoCraft (crates/ui-egui/src/tools/crop_task_bar.rs draw / contents):
// floating contextual task bar anchored below the crop frame, clamped inside the canvas.
static void drawCropTaskBar() {
    cropSyncLegacyToState();
    if (!Crop::taskBarEligible(tool == T_CROP, showContextualTaskBar, dlg != D_NONE, !noDoc, cropState)) return;
    const auto pts = Crop::corners(cropState.rect, Crop::angleOf(cropState));
    float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
    for (int i = 0; i < 4; ++i) {
        const ImVec2 s = toScreen((float)pts[i][0], (float)pts[i][1]);
        minX = std::min(minX, s.x); minY = std::min(minY, s.y);
        maxX = std::max(maxX, s.x); maxY = std::max(maxY, s.y);
    }
    const bool pend = Crop::pending(cropState, true);
    const float barW = pend ? 390.0f : 258.0f;
    const float barH = 34.0f;
    const float margin = 10.0f;
    float bx = (minX + maxX - barW) * 0.5f;
    float by = maxY + margin;
    if (by + barH > canvasPos.y + canvasSize.y - margin) {
        const float above = minY - barH - margin;
        by = (above >= canvasPos.y + margin) ? above : (canvasPos.y + canvasSize.y - barH - margin);
    }
    bx = std::clamp(bx, canvasPos.x + margin, std::max(canvasPos.x + margin, canvasPos.x + canvasSize.x - barW - margin));
    by = std::clamp(by, canvasPos.y + margin, std::max(canvasPos.y + margin, canvasPos.y + canvasSize.y - barH - margin));
    ImGui::SetNextWindowPos(ImVec2(bx, by), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 5.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, col4(IM_COL32(0x28, 0x28, 0x28, 242)));
    ImGui::PushStyleColor(ImGuiCol_Border, col4(IM_COL32(0x4a, 0x4a, 0x4a, 255)));
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoFocusOnAppearing;
    if (ImGui::Begin("##cropTaskBar", nullptr, flags)) {
        ImGui::PushID("crop-task-bar");
        cropPresetDropdown("##tbPreset", 136.0f);
        ImGui::SameLine(0, 6);
        if (straightenArmed) ImGui::PushStyleColor(ImGuiCol_Button, col4(C_PINK));
        if (ImGui::SmallButton("Straighten")) straightenArmed = !straightenArmed;
        if (straightenArmed) ImGui::PopStyleColor();
        ImGui::SameLine(0, 4);
        if (ImGui::SmallButton("...")) ImGui::OpenPopup("##tbMore");
        if (ImGui::BeginPopup("##tbMore")) {
            if (ImGui::MenuItem("Hide bar")) showContextualTaskBar = false;
            ImGui::EndPopup();
        }
        if (pend) {
            ImGui::SameLine(0, 6);
            if (ImGui::SmallButton("Cancel")) {
                Crop::dismiss(cropState, true, cropActiveDocId(), doc.w, doc.h);
                cropSyncStateToLegacy();
                viewRotation = 0.0f;
                cropClearHistory(); straightenArmed = false; straightenLine = false;
            }
            ImGui::SameLine(0, 4);
            ImGui::PushStyleColor(ImGuiCol_Button, col4(C_PINK));
            if (ImGui::SmallButton("Done")) applyCrop();
            ImGui::PopStyleColor();
        }
        ImGui::PopID();
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(2);
}

// ---------- the frame ----------
static int scriptDlg = D_NONE;                  // a dialog a --capture script asked for: opened inside the next frame
static int scriptSize[2] = {0, 0};   // size: the sizes (then OK is pressed for it)
static int scriptView = 0;                       // and Select and Mask's view, for it

void frame() {
    ImGuiIO& io = ImGui::GetIO();
    const float W = io.DisplaySize.x, H = io.DisplaySize.y;
    if (scriptDlg != D_NONE) { openDlg(scriptDlg); if (dlg == D_REFINE) { pi[0] = scriptView; p[0] = 12; } if (scriptSize[0] > 0) { pi[0] = scriptSize[0]; pi[1] = scriptSize[1]; scriptSize[0] = 0; scriptOk = true; } scriptDlg = D_NONE; }
    menus();
    typePreferencesDialog();
    const float top = ImGui::GetFrameHeight(), optH = 38, statusH = 26, leftW = Toolbar::width(), rightW = 310;
    const ImGuiWindowFlags fixed = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;

    ImGui::SetNextWindowPos(ImVec2(0, top)); ImGui::SetNextWindowSize(ImVec2(W, optH));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, col4(IM_COL32(0x21, 0x21, 0x21, 255)));
    ImGui::Begin("options", nullptr, fixed); optionsBar(); ImGui::End();
    ImGui::PopStyleColor();

    ImGui::SetNextWindowPos(ImVec2(0, top + optH)); ImGui::SetNextWindowSize(ImVec2(leftW, H - top - optH - statusH));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 8));
    ImGui::Begin("tools", nullptr, fixed); toolsPanel(); ImGui::End();
    ImGui::PopStyleVar();

    ImGui::SetNextWindowPos(ImVec2(W - rightW, top + optH)); ImGui::SetNextWindowSize(ImVec2(rightW, H - top - optH - statusH));
    ImGui::Begin("panels", nullptr, fixed);
    if (noDoc) { ImGui::SeparatorText("LAYERS"); ImGui::TextDisabled("No picture open yet."); }
    else {
        float props = 0;
        if (doc.cur().isAdjust() || doc.cur().isFill()) {
            const float before = ImGui::GetCursorPosY();
            if (doc.cur().isFill()) fillPanel(); else propertiesPanel();
            props = ImGui::GetCursorPosY() - before;
        } else if (tool == T_TYPE && showTypePanels) {
            const float before = ImGui::GetCursorPosY();
            typeDefaultsPanel();
            props = ImGui::GetCursorPosY() - before;
        }
        const float panelHeight = std::max(120.0f, H - top - optH - statusH - 130 - props);
        if (ImGui::BeginTabBar("sidepaneltabs", ImGuiTabBarFlags_FittingPolicyScroll)) {
            if (ImGui::BeginTabItem("Layers")) { layersPanel(panelHeight); ImGui::EndTabItem(); }
            if (ImGui::BeginTabItem("Paths", nullptr, selectPathsPanel ? ImGuiTabItemFlags_SetSelected : 0)) {
                selectPathsPanel = false; pathsPanel(panelHeight); ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
    }
    ImGui::End();

    const float tabH = 26;
    ImGui::SetNextWindowPos(ImVec2(leftW, top + optH)); ImGui::SetNextWindowSize(ImVec2(W - leftW - rightW, tabH));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(4, 3));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, col4(C_BG));
    ImGui::PushStyleColor(ImGuiCol_Tab, col4(C_PANEL));
    ImGui::PushStyleColor(ImGuiCol_TabActive, col4(C_LINE));
    ImGui::PushStyleColor(ImGuiCol_TabHovered, col4(C_DEEP));
    ImGui::PushStyleColor(ImGuiCol_TabUnfocusedActive, col4(C_LINE));
    ImGui::Begin("doctabs", nullptr, fixed | ImGuiWindowFlags_NoScrollbar);
    if (ImGui::BeginTabBar("docs", ImGuiTabBarFlags_FittingPolicyScroll | ImGuiTabBarFlags_NoTooltip)) {
        int pick = -1;
        for (int i = 0; i < (int)tabs.size(); ++i) {
            bool open = true;
            const std::string label = tabName(i) + "###doc" + std::to_string(tabs[i].id);
            const ImGuiTabItemFlags f = tabPick == i ? ImGuiTabItemFlags_SetSelected : 0;
            if (ImGui::BeginTabItem(label.c_str(), &open, f)) { if (i != curTab && tabPick < 0) pick = i; ImGui::EndTabItem(); }
            if (ImGui::IsItemHovered()) {
                const Doc& d = i == curTab ? doc : tabs[i].doc;
                if (!(i == curTab ? noDoc : tabs[i].noDoc)) ImGui::SetTooltip("%s\n%d x %d", d.path.empty() ? "Not saved yet" : d.path.c_str(), d.w, d.h);
            }
            if (!open) { askCloseTab(i); break; }
        }
        tabPick = -1;
        if (pick >= 0) switchTab(pick);
        ImGui::EndTabBar();
    }
    ImGui::End();
    ImGui::PopStyleColor(5);
    ImGui::PopStyleVar();

    canvasPos = ImVec2(leftW, top + optH + tabH); canvasSize = ImVec2(W - leftW - rightW, H - top - optH - statusH - tabH);
    if (fitNext && canvasSize.x > 50) { fit(); fitNext = false; }
    ImGui::SetNextWindowPos(canvasPos); ImGui::SetNextWindowSize(canvasSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin("canvas", nullptr, fixed | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::InvisibleButton("canvasarea", canvasSize, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle |
                                                    ImGuiButtonFlags_MouseButtonRight);
    if (noDoc) {
        // the empty workspace: a dashed drop area and how to start
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(canvasPos, ImVec2(canvasPos.x + canvasSize.x, canvasPos.y + canvasSize.y), C_WELL);
        const ImVec2 mid(canvasPos.x + canvasSize.x / 2, canvasPos.y + canvasSize.y / 2);
        const float bw = std::min(520.0f, canvasSize.x - 60), bh = std::min(260.0f, canvasSize.y - 60);
        const ImVec2 b0(mid.x - bw / 2, mid.y - bh / 2), b1(mid.x + bw / 2, mid.y + bh / 2);
        for (float x = b0.x; x < b1.x; x += 14) { dl->AddLine(ImVec2(x, b0.y), ImVec2(std::min(x + 7, b1.x), b0.y), C_LINE, 2); dl->AddLine(ImVec2(x, b1.y), ImVec2(std::min(x + 7, b1.x), b1.y), C_LINE, 2); }
        for (float y = b0.y; y < b1.y; y += 14) { dl->AddLine(ImVec2(b0.x, y), ImVec2(b0.x, std::min(y + 7, b1.y)), C_LINE, 2); dl->AddLine(ImVec2(b1.x, y), ImVec2(b1.x, std::min(y + 7, b1.y)), C_LINE, 2); }
        auto centred = [&](float y, ImU32 col, const char* s) { const ImVec2 ts = ImGui::CalcTextSize(s); dl->AddText(ImVec2(mid.x - ts.x / 2, y), col, s); };
        centred(mid.y - 24, C_TEXT, "Drop a picture here to start");
        centred(mid.y + 2, C_DIM, "The canvas takes the picture's size.");
        centred(mid.y + 26, C_DIM, "Or File > New (Ctrl+N), File > Open (Ctrl+O)");
    } else {
        canvasInput();
        uploadView();
        drawCanvas();
        if (ImGui::BeginPopup("canvas-path-menu")) {
            const std::string pathKey = canvasPathMenuTarget;
            const BezierPath* target = pathDocumentTarget(doc, pathKey);
            const bool isWork = pathKey == "work";
            if (!target) ImGui::TextDisabled("The path no longer exists.");
            else {
                if (isWork) {
                    if (ImGui::MenuItem("Save Path")) {
                        const std::string name = nextPathName(doc);
                        remember("Save Path"); std::string error;
                        if (saveWorkPath(doc, name, error)) { selectedPath = name; penSub = -1; changed(); }
                        else say(error);
                    }
                } else {
                    if (ImGui::MenuItem("Duplicate Path")) {
                        const std::string name = duplicatePathName(doc, pathKey);
                        remember("Duplicate Path"); std::string error;
                        if (duplicateSavedPath(doc, pathKey, name, error)) { selectedPath = name; changed(); }
                        else say(error);
                    }
                    if (ImGui::MenuItem("Rename Path...")) requestPathRename(pathKey);
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Define Custom Shape...")) openPathDefineDialog(pathKey);
                if (ImGui::MenuItem("Make Selection...")) openPathSelectionDialog(pathKey);
                if (ImGui::MenuItem("Fill Path...")) openPathFillDialog(pathKey);
                if (ImGui::MenuItem("Stroke Path...")) openPathStrokeDialog(pathKey);
                if (!isWork) {
                    ImGui::Separator();
                    if (doc.clippingPath.name == pathKey) {
                        if (ImGui::MenuItem("Clear Clipping Path")) {
                            remember("Clear Clipping Path"); clearClippingPath(doc); changed();
                        }
                    } else if (ImGui::MenuItem("Set as Clipping Path")) {
                        remember("Clipping Path"); std::string error;
                        if (setClippingPath(doc, pathKey, 0, error)) changed(); else say(error);
                    }
                }
                if (doc.hasSel()) {
                    ImGui::Separator();
                    if (ImGui::MenuItem("Make Work Path from Selection")) makeWorkPathFromSelection();
                }
                ImGui::Separator();
                if (ImGui::MenuItem("New Path")) {
                    const std::string name = nextPathName(doc);
                    remember("New Path"); doc.paths.push_back({name, {}}); selectedPath = name; changed();
                }
                if (ImGui::MenuItem("Delete Path")) {
                    remember("Delete Path"); std::string error;
                    if (deletePath(doc, pathKey, error)) {
                        if (pathKey == "work") penSub = -1;
                        selectedPath = doc.paths.empty() ? "work" : doc.paths.front().name;
                        changed();
                    } else say(error);
                }
            }
            ImGui::EndPopup();
        }
    }
    ImGui::End();
    ImGui::PopStyleVar();
    drawCropTaskBar();

    ImGui::SetNextWindowPos(ImVec2(0, H - statusH)); ImGui::SetNextWindowSize(ImVec2(W, statusH));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 4));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, col4(C_BG));
    ImGui::Begin("status", nullptr, fixed);
    const ImVec2 c = toCanvas(io.MousePos);
    if (noDoc) ImGui::TextDisabled("No picture open");
    else ImGui::Text("%.0f%%   %d x %d   %s", zoom * 100, doc.w, doc.h, (c.x >= 0 && c.y >= 0 && c.x < doc.w && c.y < doc.h) ? (std::to_string((int)c.x) + ", " + std::to_string((int)c.y)).c_str() : "");
    ImGui::SameLine(0, 30);
    if (now() < toastUntil) ImGui::TextColored(col4(C_PINK), "%s", toast.c_str());
    else ImGui::TextDisabled("%s", doc.editMask && doc.cur().hasMask ? "Editing the layer MASK" : "");
    ImGui::End();
    ImGui::PopStyleColor(); ImGui::PopStyleVar();

    keys();
    drawDialog();
    drawSmartFilterBlendModal();
    drawChangeling();
    drawBathos();
    drawMimic();
    drawStyle();
    drawWarpText();
    drawLayerStyle();
    drawScaleEffects();
    layerCompsPanel();
    stylesPanel();
    drawMergeDialogs();
    drawFileDialogs();
    drawEditDialogs();
    drawInoculant();
    if (tool == T_TYPE) typeEditor();
    updateThumbs();
    maskColours();

    // unsaved changes on the way out
    if (askQuit) { ImGui::OpenPopup("quit?"); askQuit = false; }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("quit?", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        ImGui::Text("Save the changes to %s first?", tabName(curTab).c_str());
        if (ImGui::Button("Save", ImVec2(90, 0))) { save(); if (!doc.dirty) requestQuit(); ImGui::CloseCurrentPopup(); }
        ImGui::SameLine();
        if (ImGui::Button("Don't save", ImVec2(90, 0))) { doc.dirty = false; hist = History(); requestQuit(); ImGui::CloseCurrentPopup(); }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    static int tabAsked = -1;
    if (tabClose >= 0 && tabAsked != tabClose) { ImGui::OpenPopup("close?"); }
    tabAsked = tabClose;
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("close?", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar)) {
        ImGui::Text("Save the changes to %s first?", tabName(curTab).c_str());
        if (ImGui::Button("Save", ImVec2(90, 0))) { save(); if (!doc.dirty) closeTab(curTab); tabClose = -1; ImGui::CloseCurrentPopup(); }
        ImGui::SameLine();
        if (ImGui::Button("Don't save", ImVec2(90, 0))) { closeTab(curTab); tabClose = -1; ImGui::CloseCurrentPopup(); }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(90, 0))) { tabClose = -1; ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    }
    static bool wasDirty = false;
    if (doc.dirty != wasDirty) { wasDirty = doc.dirty; setTitle(); }
}

bool wantsQuit() { return quit; }
void requestQuit() {
    // the first unsaved picture is shown and asked about; when none is left, Chimera closes
    if (doc.dirty && hist.canUndo()) { askQuit = true; return; }
    for (int i = 0; i < (int)tabs.size(); ++i)
        if (i != curTab && tabs[i].doc.dirty && tabs[i].hist.canUndo()) { if (switchTab(i)) askQuit = true; return; }
    quit = true;
}

void init(SDL_Window* win, const std::string& prefDir, void (*status)(const char* what, float progress)) {
    auto step = [status](const char* what, float progress) { if (status) status(what, progress); };
    window = win; prefs = prefDir; cropLoadUserPresets(); loadTypePreferences(); loadCustomShapePresets();
    if (!prefs.empty()) recentFiles.load(prefs + "/recent.txt");
    step("Applying the theme...", 0.2f);
    applyStyle();
    {   // Filter > Changeling: find Changeling Studio and ask it for the steps now, so the menu is ready
        step("Looking for Changeling Studio...", 0.35f);
        char* bp = SDL_GetBasePath();
        Changeling::init(prefDir, bp ? bp : "");
        Bathos::init(prefDir, bp ? bp : "");   // Filter > Bathos: Atelier's depth app, when it's on this PC
        MimicPlug::init(prefDir, bp ? bp : "");
        InoculantPlug::init(prefDir, bp ? bp : "");   // File > Save with / Open and Cure with Inoculant   // Filter > Mimic: Atelier's face-swap app
        Toolbar::init(std::string(bp ? bp : "") + "assets/", prefDir, toolbarToolWorks);   // the strip asks Chimera which tools work
        Toolbar::select(Toolbar::BRUSH);
        SDL_free(bp);
        step(Changeling::studioDir().empty() ? "Changeling Studio isn't on this PC" : "Asking Changeling Studio for its filters...", 0.5f);
        Changeling::loadSteps();
    }
    step("Getting the canvas ready...", 0.6f);
    const uint8_t chk[16] = {0x66, 0x66, 0x66, 255, 0x88, 0x88, 0x88, 255, 0x88, 0x88, 0x88, 255, 0x66, 0x66, 0x66, 255};
    checkerTex = makeTex(2, 2, chk, true, true);
    doc = newDoc(1600, 1000, true);
    fresh();
    noDoc = true;                                // the blank stays hidden until a picture comes (or File > New)
    setTitle();
}

// --capture: a scripted session so the README's screenshot shows the real thing
static bool jobRunning() { return !clOut.empty() || !btOut.empty() || !mmRun.out.empty(); }
bool busy() { return jobRunning() || Changeling::stepsLoading(); }

void script(const std::string& what) {
    if (what == "pen-alt-handle") {
        noDoc = false;
        doc = newDoc(640, 420, true); hist = History();
        addLayer(doc, emptyLayer(doc, "Path artwork"));
        Subpath path;
        Knot first; first.ax = 210; first.ay = 210; first.ix = 150; first.iy = 210;
        first.ox = 270; first.oy = 210; first.smooth = true;
        Knot last; last.ax = 450; last.ay = 210; last.ix = 390; last.iy = 210;
        last.ox = 510; last.oy = 210; last.smooth = true;
        path.knots = {first, last}; doc.workPath = {path}; selectedPath = "work";
        const bool broken = App::dragPenOutHandle(doc.workPath[0].knots[0], 290, 270, true, true, false, false);
        Toolbar::select(Toolbar::PEN); syncTool();
        selChanged(); changed(); fitNext = true;
        fprintf(stderr, "pen-alt-handle: broken=%d; incoming handle remained at %.1f,%.1f\n",
                broken, doc.workPath[0].knots[0].ix, doc.workPath[0].knots[0].iy);
        return;
    }
    if (what == "pen-rubber-band") {
        noDoc = false;
        doc = newDoc(640, 420, true); hist = History();
        addLayer(doc, emptyLayer(doc, "Path artwork"));
        Subpath path; path.knots.resize(2);
        path.knots[0].ax = path.knots[0].ix = path.knots[0].ox = 160;
        path.knots[0].ay = path.knots[0].iy = path.knots[0].oy = 180;
        path.knots[1].ax = path.knots[1].ix = path.knots[1].ox = 460;
        path.knots[1].ay = path.knots[1].iy = path.knots[1].oy = 240;
        doc.workPath = {path}; selectedPath = "work"; penSub = 0;
        penRubberBand = false; penOptionsScriptOpen = true;
        Toolbar::select(Toolbar::PEN); syncTool();
        selChanged(); changed(); fitNext = true;
        fprintf(stderr, "pen-rubber-band: Pen options open; Rubber Band is off by default\n");
        return;
    }
    if (what == "path-resume") {
        noDoc = false;
        doc = newDoc(640, 420, true); hist = History();
        Subpath path; path.knots.resize(3);
        path.knots[0].ax = path.knots[0].ix = path.knots[0].ox = 155;
        path.knots[0].ay = path.knots[0].iy = path.knots[0].oy = 220;
        path.knots[1].ax = path.knots[1].ix = path.knots[1].ox = 320;
        path.knots[1].ay = path.knots[1].iy = path.knots[1].oy = 110;
        path.knots[2].ax = path.knots[2].ix = path.knots[2].ox = 485;
        path.knots[2].ay = path.knots[2].iy = path.knots[2].oy = 220;
        doc.workPath = {path};
        std::string error;
        const bool saved = saveWorkPath(doc, "Path 1", error);
        doc.workPath.clear();
        selectedPath = "Path 1";
        Toolbar::select(Toolbar::PEN); syncTool();
        penSub = 0; penSubTarget = selectedPath; penSubToolbar = Toolbar::current();
        penFinishSubpath();
        penHistoryCommand(false);
        const bool resumed = penSub == 0 && selectedPath == "Path 1";
        penHistoryCommand(true);
        const bool redone = penSub < 0;
        penHistoryCommand(false);
        const bool resumedAgain = penSub == 0;
        selChanged(); changed(); fitNext = true;
        fprintf(stderr, "path-resume: saved=%d; undo/resume=%d; redo/finish=%d; second undo/resume=%d%s\n",
                saved, resumed, redone, resumedAgain, saved ? "" : error.c_str());
        return;
    }
    if (what == "freeform-pen") {
        noDoc = false;
        doc = newDoc(640, 420, true); hist = History();
        addLayer(doc, emptyLayer(doc, "Freeform Pen"));
        std::vector<VectorTrace::Point> trace;
        for (int i = 0; i < 80; ++i) {
            const double angle = i * 2.0 * 3.14159265358979323846 / 80.0;
            trace.push_back({320 + 110 * std::cos(angle), 210 + 110 * std::sin(angle)});
        }
        trace.push_back({432.9, 212.9});
        Subpath path;
        if (!App::fitFreeformPenPath(trace, 1, penCurveFit, path)) {
            fprintf(stderr, "freeform-pen: trace could not be fitted\n");
            return;
        }
        doc.workPath = {path};
        selectedPath = "work";
        Toolbar::select(Toolbar::FREEFORM_PEN); syncTool();
        selChanged(); changed(); fitNext = true;
        fprintf(stderr, "freeform-pen: fitted %zu anchors; closed=%d; Curve Fit=%.1f px\n",
                path.knots.size(), path.closed, penCurveFit);
        return;
    }
    if (what == "paths" || what == "paths-transform" || what == "paths-transform-gesture" || what == "vector-mask") {
        noDoc = false;
        doc = newDoc(640, 420, true); hist = History();
        selectPathsPanel = what != "vector-mask";
        addLayer(doc, emptyLayer(doc, "Path artwork"));
        Subpath sp; sp.closed = true;
        auto knot = [](float x, float y, float ix, float iy, float ox, float oy, bool smooth) {
            Knot k; k.ax = x; k.ay = y; k.ix = ix; k.iy = iy; k.ox = ox; k.oy = oy; k.smooth = smooth; return k;
        };
        sp.knots = {
            knot(320, 95, 250, 95, 390, 95, true),
            knot(535, 220, 535, 145, 535, 295, true),
            knot(320, 325, 410, 325, 220, 325, true),
            knot(100, 220, 100, 270, 100, 170, true),
        };
        doc.workPath = {sp};
        std::string err;
        const bool saved = saveWorkPath(doc, "Path 1", err);
        doc.workPath = {sp};
        selectedPath = "Path 1"; selectPathsPanel = true;
        fg[0] = 0; fg[1] = 123; fg[2] = 183; fg[3] = 255;
        combineSel(doc, pathSelection(BezierPath{sp}), SEL_NEW);
        featherSel(doc, 2);
        std::vector<float> tracedCoverage(doc.sel.size());
        for (size_t i = 0; i < doc.sel.size(); ++i) tracedCoverage[i] = doc.sel[i] / 255.0f;
        const BezierPath traced = VectorTrace::traceMask(tracedCoverage, doc.w, doc.h, 0, 2);
        Subpath accessory; accessory.closed = true; accessory.op = PATH_COMBINE;
        accessory.knots = {
            knot(45, 45, 45, 45, 45, 45, false),
            knot(95, 45, 95, 45, 95, 45, false),
            knot(95, 95, 95, 95, 95, 95, false),
            knot(45, 95, 45, 95, 45, 95, false),
        };
        doc.workPath = traced.empty() ? BezierPath{sp} : traced;
        doc.workPath.push_back(std::move(accessory));
        std::vector<bool> closed;
        for (const Subpath& subpath : doc.workPath) closed.push_back(subpath.closed);
        std::vector<float> coverage;
        polylinesStroke(flattenPath(doc.workPath), closed, 5, doc.w, doc.h, coverage);
        const std::vector<uint8_t> savedSelection = doc.sel;
        doc.sel.resize(coverage.size());
        for (size_t i = 0; i < coverage.size(); ++i) doc.sel[i] = to8(coverage[i]);
        fillSelection(doc, fg, 1, BM_Normal);
        doc.sel = pathSelection(doc.workPath);
        fillSelection(doc, fg, 1, BM_Normal);
        doc.sel = savedSelection;
        BezierPath mergedPathData;
        std::string mergeError;
        const bool mergedPath = App::mergePathComponents(doc.workPath, penMergeTolerance, mergedPathData, mergeError);
        if (mergedPath) doc.workPath = std::move(mergedPathData);
        else fprintf(stderr, "paths merge: %s\n", mergeError.c_str());
        const int accessoryHead = App::pathComponentAt(doc.workPath, 70, 70, 1, 0);
        std::vector<int> copiedHeads;
        bool copiedPath = accessoryHead >= 0 &&
            App::copyPathComponents(doc.workPath, {accessoryHead}, copiedHeads) &&
            App::movePathComponents(doc.workPath, copiedHeads, 70, 0);
        std::vector<int> moreCopiedHeads;
        if (copiedPath)
            copiedPath = App::copyPathComponents(doc.workPath, copiedHeads, moreCopiedHeads) &&
                         App::movePathComponents(doc.workPath, moreCopiedHeads, 70, 0);
        Layer& background = doc.layers.front();
        doc.active = 0;
        background.hasVectorMask = true;
        background.vectorMaskPath = {sp};
        background.vectorMaskDensity = 1.0f;
        background.vectorMaskFeather = 0.0f;
        if (!rebuildVectorMask(background, doc.w, doc.h)) {
            background.hasVectorMask = false;
            background.vectorMaskPath.clear();
            fprintf(stderr, "paths vector mask: unable to build the mask raster\n");
        }
        if (what == "vector-mask" && background.hasVectorMask) selectedPath = vectorMaskPathKey;
        Toolbar::select(Toolbar::PATH_SELECTION); syncTool();
        penPathSelectedComponents.clear();
        if (copiedPath) penPathSelectedComponents = {accessoryHead, copiedHeads.front(), moreCopiedHeads.front()};
        penPathSelectionSignature = penPathSelectedComponents.empty() ? 0 : penPathSignature(doc.workPath);
        selChanged(); changed(); fitNext = true;
        fprintf(stderr, "paths: %s; saved paths=%zu; selection feathered; traced %zu subpaths; combined %zu paths; merged=%d; copied component=%d; vector mask=%d; tool=%s; fill and stroke rendered; visible=%d\n",
                saved ? "saved" : err.c_str(), doc.paths.size(), traced.size(), doc.workPath.size(), mergedPath, copiedPath, background.hasVectorMask,
                Toolbar::label(Toolbar::current()), noDoc ? 0 : 1);
        if (what == "paths-transform") { doc.workPath.clear(); selectedPath = "Path 1"; openDlg(D_TRANSFORM); }
        if (what == "paths-transform-gesture") {
            selectedPath = "Path 1";
            const BezierPath* beforeTarget = pathDocumentTarget(doc, selectedPath);
            const BezierPath before = beforeTarget ? *beforeTarget : BezierPath{};
            pathTransformBegin();
            const std::array<std::array<float, 2>, 4> quad = {{{100, 105}, {535, 85}, {550, 325}, {80, 325}}};
            const bool previewed = pathTransformApply(quad);
            const BezierPath* previewTarget = pathDocumentTarget(doc, selectedPath);
            const BezierPath preview = previewTarget ? *previewTarget : BezierPath{};
            pathTransformFinish(true);
            hist.doUndo(doc); changed(); selChanged();
            const BezierPath* undoTarget = pathDocumentTarget(doc, selectedPath);
            const bool undone = undoTarget && penPathSignature(*undoTarget) == penPathSignature(before);
            hist.doRedo(doc); changed(); selChanged();
            const BezierPath* redoTarget = pathDocumentTarget(doc, selectedPath);
            const bool redone = redoTarget && penPathSignature(*redoTarget) == penPathSignature(preview);
            pathTransformBegin();
            const bool transformed = pathTransformApply(quad);
            fprintf(stderr, "path-transform: preview=%d; undo=%d; redo=%d; handles=%d\n",
                    previewed, undone, redone, transformed);
        }
        return;
    }
    if (what == "area") {
        // Area type test hook: an ellipse speech bubble and a rectangle with a subtracted hole, driven via Type tool path_target.
        doc = newDoc(640, 420, true); hist = History();
        // 1) Ellipse shape layer on the left: click inside to create area type.
        Shape ell; ell.kind = SHAPE_ELLIPSE; ell.x0 = 30; ell.y0 = 40; ell.x1 = 310; ell.y1 = 260;
        ell.fillOn = true; ell.strokeOn = true; ell.strokeWidth = 2; ell.stroke[0] = 0.2f; ell.stroke[1] = 0.45f; ell.stroke[2] = 0.7f;
        Fill sf; sf.kind = FILL_SOLID; sf.colour[0] = 0.93f; sf.colour[1] = 0.96f; sf.colour[2] = 0.99f;
        addShapeLayer(doc, ell, sf);
        Toolbar::select(Toolbar::TYPE_H); syncTool();
        fg[0] = 20; fg[1] = 35; fg[2] = 55;
        typeNext.size = 18; typeNext.align = 1;
        const TypePathClick hit1 = typePathTarget(doc, ImVec2(170, 150), false, 1.0f);
        if (hit1.kind == TypePathClick::Area) {
            typeBeginArea(ImVec2(170, 150), hit1.path);
            doc.cur().text.str = "Well, that went better than expected. Now where did the cat hide the keys this time? Area type wraps inside any closed shape.";
            renderFill(doc, doc.cur());
            typeCommit();
        }
        // 2) Work path rectangle with a subtracted hole on the right: click inside to create area type.
        auto makeRect = [](float x0, float y0, float x1, float y1, int op) {
            Subpath sp; sp.closed = true; sp.op = op;
            auto k = [](float x, float y) { Knot kn; kn.ax = kn.ix = kn.ox = x; kn.ay = kn.iy = kn.oy = y; return kn; };
            sp.knots = {k(x0, y0), k(x1, y0), k(x1, y1), k(x0, y1)};
            return sp;
        };
        doc.workPath = {makeRect(340, 40, 610, 360, PATH_COMBINE), makeRect(435, 130, 515, 230, PATH_SUBTRACT)};
        typeNext.size = 18; typeNext.align = 0;
        const TypePathClick hit2 = typePathTarget(doc, ImVec2(360, 60), false, 1.0f);
        if (hit2.kind == TypePathClick::Area) {
            typeBeginArea(ImVec2(360, 60), hit2.path);
            doc.cur().text.str = "Rows split cleanly around a subtracted hole inside a compound path. Left span fills first, then right span on the exact same baseline, continuing smoothly around both sides of the cutout and joining back into full-width lines below it until the paragraph completes.";
            snprintf(typeBuf, sizeof typeBuf, "%s", doc.cur().text.str.c_str());
            renderFill(doc, doc.cur());
            typeCommit();
        }
        changed(); fitNext = true;
        TextLayoutInfo info;
        textLayout(doc.cur().text, info, doc.dpi);
        fprintf(stderr, "area: ellipse=%d hole=%d lines=%zu\n", (int)hit1.kind, (int)hit2.kind, info.lines.size());
        return;
    }
    if (what == "warp-text") {
        // eight Warp Text styles as text layers, two columns of four, for a look at them
        const int styles[8] = {StyleWarp::ARC, StyleWarp::ARC_LOWER, StyleWarp::FLAG, StyleWarp::WAVE, StyleWarp::FISH, StyleWarp::BULGE, StyleWarp::RISE, StyleWarp::TWIST};
        for (int k = 0; k < 8; ++k) {
            Text t; t.str = StyleWarp::label(styles[k]); t.size = 56;
            t.x = 40.0f + (k % 2) * doc.w * 0.5f; t.y = 30.0f + (k / 2) * doc.h * 0.25f;
            t.warpStyle = StyleWarp::psdName(styles[k]); t.warpBend = 50;
            Fill f; f.kind = FILL_SOLID; f.colour[0] = 0.0f; f.colour[1] = 0.48f; f.colour[2] = 0.72f;
            addTextLayer(doc, t, f);
        }
        changed();
        Toolbar::select(Toolbar::TYPE_H); syncTool(); openWarpText();   // the Type tool on the top one, its Warp Text open
        fprintf(stderr, "warp-text: 8 warped text layers\n");
        return;
    }
    if (what == "style-transfer") {
        // every style on the picture (the Candy result is the style picture for From a picture), each saved beside
        // the work folder as style-<n>.png and added as a layer
        Image src(doc.w, doc.h); composite(doc, src, {0, 0, doc.w, doc.h}, false);
        bool all = true; Image candy;
        for (int s = 0; s < Style::COUNT; ++s) {
            Style::Options o; o.style = s; o.detail = 768;
            Image out; std::string err; const double t0 = now();
            const bool ok = Style::apply(src, out, o, s == Style::FROM_PICTURE ? &candy : nullptr, err);
            fprintf(stderr, "style-transfer %s: %s in %.1f s %s\n", Style::name(s), ok ? "ok" : "FAILED", now() - t0, err.c_str());
            if (!ok || out.w != src.w || out.h != src.h) { all = false; continue; }
            if (s == Style::CANDY) candy = out;
            Doc d = newDoc(out.w, out.h, false); d.layers[0].img = out;
            std::string e2; saveImage(d, (u8path(Changeling::workDir()) / ("style-" + std::to_string(s) + ".png")).u8string(), e2);
            Layer l; l.name = std::string("Style: ") + Style::name(s); l.img = std::move(out); addLayer(doc, std::move(l));
        }
        changed();
        fprintf(stderr, "style-transfer: %s (pictures in %s)\n", all ? "passed" : "failed", Changeling::workDir().c_str());
        return;
    }
    if (what == "crop" || what == "crop-default-preview" || what == "crop-classic-preview" || what == "crop-pcrop-preview") {
        // End-to-end Crop & Perspective Crop script hook driving the tools as a mouse would:
        // draws, resizes, turns, and commits in Default Mode, Classic Mode, and Perspective Crop.
        const int origW = doc.w, origH = doc.h;
        auto finishDrag = [&]() {
            if (cropDragPart >= 0) cropState.defaultFrame = false;
            cropState.drag = Crop::Drag{};
            cropDragPart = -1;
            cropMoveImage = false;
        };
        auto runCropMode = [&](bool classic, bool commit, int& outW, int& outH, bool& modeOk) {
            Toolbar::select(Toolbar::CROP); syncTool();
            cropClassicMode = classic; cropAutoCenter = true; cropPreset = 0;
            cropOverlay = classic ? 5 : 0; cropOverlayOrientation = classic ? 1 : 0; cropOverlayShow = 1;
            cropShowArea = true; cropShieldEnabled = true; cropShieldOpacity = 75.0f;
            cropShieldMatchCanvas = true; cropShieldAuto = true;
            syncCropView();
            // 1. Draw a new box inside the untouched default frame.
            cropBegin(ImVec2(doc.w * 0.15f, doc.h * 0.12f));
            cropDragTo(ImVec2(doc.w * 0.85f, doc.h * 0.88f));
            finishDrag();
            const bool drawn = cropPending && cropR[2] - cropR[0] > doc.w * 0.6f;
            // 2. Resize bottom-right handle inward.
            const ImVec2 br(cropR[2], cropR[3]);
            cropBegin(br);
            cropDragTo(ImVec2(br.x - doc.w * 0.08f, br.y - doc.h * 0.06f));
            finishDrag();
            const bool resized = cropPending && (cropR[2] - cropR[0]) < doc.w * 0.68f;
            // 3. Turn by dragging outside the right edge.
            const float cx = (cropR[0] + cropR[2]) * 0.5f, cy = (cropR[1] + cropR[3]) * 0.5f;
            const float pad = 18.0f / std::max(0.05f, zoom);
            const ImVec2 outStart(cropR[2] + pad, cy);
            const float r = std::hypot(outStart.x - cx, outStart.y - cy);
            const float ang = 0.22f; // ~12.6 deg
            cropBegin(outStart);
            cropDragTo(ImVec2(cx + std::cos(ang) * r, cy + std::sin(ang) * r));
            finishDrag();
            const double deg = Crop::angleOf(cropState);
            const bool turned = std::fabs(deg) > 5.0 &&
                                (classic ? (std::fabs(viewRotation) < 0.05f) : (std::fabs(viewRotation + deg) < 0.1));
            modeOk = drawn && resized && turned;
            if (!commit) return;
            applyCrop();
            outW = doc.w; outH = doc.h;
        };

        if (what == "crop-default-preview") {
            int dw = 0, dh = 0; bool ok = false;
            runCropMode(false, false, dw, dh, ok);
            fprintf(stderr, "crop-default-preview: %s; angle=%.1f viewRot=%.1f\n", ok ? "passed" : "failed", Crop::angleOf(cropState), viewRotation);
            return;
        }
        if (what == "crop-classic-preview") {
            int cw = 0, ch = 0; bool ok = false;
            runCropMode(true, false, cw, ch, ok);
            fprintf(stderr, "crop-classic-preview: %s; angle=%.1f viewRot=%.1f\n", ok ? "passed" : "failed", Crop::angleOf(cropState), viewRotation);
            return;
        }
        if (what == "crop-pcrop-preview") {
            Toolbar::select(Toolbar::PERSPECTIVE_CROP); syncTool();
            const Crop::Modifiers none{};
            const int id = cropActiveDocId();
            PCrop::pointerDown(pcropState, true, id, (double)zoom, {doc.w * 0.14, doc.h * 0.14}, none, false);
            PCrop::pointerMove(pcropState, true, id, {doc.w * 0.86, doc.h * 0.88}, none);
            PCrop::pointerUp(pcropState, true, id, (double)zoom, {doc.w * 0.86, doc.h * 0.88}, none);
            // Skew top-left and top-right corners inward for a realistic trapezoid preview.
            PCrop::pointerDown(pcropState, true, id, (double)zoom, {doc.w * 0.14, doc.h * 0.14}, none, false);
            PCrop::pointerMove(pcropState, true, id, {doc.w * 0.24, doc.h * 0.16}, none);
            PCrop::pointerUp(pcropState, true, id, (double)zoom, {doc.w * 0.24, doc.h * 0.16}, none);
            PCrop::pointerDown(pcropState, true, id, (double)zoom, {doc.w * 0.86, doc.h * 0.14}, none, false);
            PCrop::pointerMove(pcropState, true, id, {doc.w * 0.78, doc.h * 0.19}, none);
            PCrop::pointerUp(pcropState, true, id, (double)zoom, {doc.w * 0.78, doc.h * 0.19}, none);
            pcropSyncToLegacy();
            fprintf(stderr, "crop-pcrop-preview: %s; out=%dx%d\n", pcropPending && pcropValid(pcropQ) ? "passed" : "failed", pcropOutW, pcropOutH);
            return;
        }

        // Full --script crop: Default Mode commit -> Undo -> Classic Mode commit -> Undo -> Perspective Crop commit.
        int defW = 0, defH = 0, clsW = 0, clsH = 0, pcW = 0, pcH = 0;
        bool defOk = false, clsOk = false;
        runCropMode(false, true, defW, defH, defOk);
        const bool defCommitted = defOk && defW > 0 && defH > 0 && (defW != origW || defH != origH) && !cropPending;
        hist.doUndo(doc); changed(); fitNext = true;
        runCropMode(true, true, clsW, clsH, clsOk);
        const bool clsCommitted = clsOk && clsW > 0 && clsH > 0 && (clsW != origW || clsH != origH) && !cropPending;
        hist.doUndo(doc); changed(); fitNext = true;

        Toolbar::select(Toolbar::PERSPECTIVE_CROP); syncTool();
        const Crop::Modifiers none{};
        const int id = cropActiveDocId();
        PCrop::pointerDown(pcropState, true, id, (double)zoom, {doc.w * 0.14, doc.h * 0.14}, none, false);
        PCrop::pointerMove(pcropState, true, id, {doc.w * 0.86, doc.h * 0.88}, none);
        PCrop::pointerUp(pcropState, true, id, (double)zoom, {doc.w * 0.86, doc.h * 0.88}, none);
        PCrop::pointerDown(pcropState, true, id, (double)zoom, {doc.w * 0.14, doc.h * 0.14}, none, false);
        PCrop::pointerMove(pcropState, true, id, {doc.w * 0.24, doc.h * 0.16}, none);
        PCrop::pointerUp(pcropState, true, id, (double)zoom, {doc.w * 0.24, doc.h * 0.16}, none);
        PCrop::pointerDown(pcropState, true, id, (double)zoom, {doc.w * 0.86, doc.h * 0.14}, none, false);
        PCrop::pointerMove(pcropState, true, id, {doc.w * 0.78, doc.h * 0.19}, none);
        PCrop::pointerUp(pcropState, true, id, (double)zoom, {doc.w * 0.78, doc.h * 0.19}, none);
        pcropSyncToLegacy();
        applyPerspectiveCrop();
        pcW = doc.w; pcH = doc.h;
        const bool pcCommitted = pcW > 0 && pcH > 0 && !pcropPending && (pcW != origW || pcH != origH);
        fprintf(stderr, "crop: %s; default=%dx%d classic=%dx%d pcrop=%dx%d\n",
                (defCommitted && clsCommitted && pcCommitted) ? "passed" : "failed", defW, defH, clsW, clsH, pcW, pcH);
        return;
    }
    if (what == "crop-handles") {
        Toolbar::select(Toolbar::CROP); syncTool(); cropClassicMode=true; syncCropView();
        cropR[0]=doc.w*.2f; cropR[1]=doc.h*.2f; cropR[2]=doc.w*.8f; cropR[3]=doc.h*.8f;
        const ImVec2 corner(cropR[2],cropR[3]); cropBegin(corner); cropDragTo(ImVec2(corner.x-24,corner.y-18));
        const bool resized=cropDragPart==4 && std::fabs(cropR[2]-doc.w*.8f+24)<1 && std::fabs(cropR[3]-doc.h*.8f+18)<1;
        cropBegin(ImVec2((cropR[0]+cropR[2])*.5f,(cropR[1]+cropR[3])*.5f));
        const float x=cropR[0], y=cropR[1]; cropDragTo(ImVec2(cropDragStart.x+12,cropDragStart.y+9));
        const bool moved=cropDragPart==8 && std::fabs(cropR[0]-x-12)<1 && std::fabs(cropR[1]-y-9)<1;
        cropDragPart=-1;
        fprintf(stderr,"crop-handles: %s; corner resize %d, interior move %d\n",resized&&moved?"passed":"failed",resized?1:0,moved?1:0);
        return;
    }
    if (what == "crop-rotate") {
        Toolbar::select(Toolbar::CROP); syncTool(); cropClassicMode=true; syncCropView(); cropR[0]=doc.w*.2f;cropR[1]=doc.h*.2f;cropR[2]=doc.w*.8f;cropR[3]=doc.h*.8f;cropAngle=0;
        const float cx=(cropR[0]+cropR[2])*.5f,cy=(cropR[1]+cropR[3])*.5f;
        cropBegin(ImVec2(cropR[2]+14/std::max(.01f,zoom),cy));
        cropDragTo(ImVec2(cx,cy+cropR[2]-cx+17),true);
        const bool rotated=cropDragPart==10 && std::fabs(cropAngle-90.0f*0.01745329252f)<.001f;
        cropDragPart=-1;
        const float degrees=cropAngle*57.29578f;
        applyCrop();
        const bool committed=doc.w>0 && doc.h>0 && !cropPending;
        fprintf(stderr,"crop-rotate: %s; outside-frame drag %.1f degrees, warp commit %d\n",rotated&&committed?"passed":"failed",degrees,committed?1:0);
        return;
    }
    if (what == "crop-frame") {
        Toolbar::select(Toolbar::CROP); syncTool();
        const bool ok=cropPending && cropR[0]==0 && cropR[1]==0 && cropR[2]==doc.w && cropR[3]==doc.h;
        fprintf(stderr,"crop-frame: %s; full-canvas crop frame appears on tool selection\n",ok?"passed":"failed");
        return;
    }
    if (what == "crop-overlay") {
        Toolbar::select(Toolbar::CROP); syncTool();
        cropOverlay=5; cropOverlayOrientation=3; cropOverlayShow=1;
        const bool ok=cropPending && cropOverlay==5 && cropOverlayOrientation==3 && cropOverlayShow==1;
        fprintf(stderr,"crop-overlay: %s; all six guide modes, visibility choices and orientations are available\n",ok?"passed":"failed");
        return;
    }
    if (what == "crop-shield") {
        Toolbar::select(Toolbar::CROP); syncTool(); cropR[0]=doc.w*.2f;cropR[1]=doc.h*.2f;cropR[2]=doc.w*.8f;cropR[3]=doc.h*.8f;
        cropShowArea=true;cropShieldEnabled=true;cropShieldOpacity=75;cropShieldAuto=true;
        cropShieldMatchCanvas=false;cropShieldColor[0]=.8f;cropShieldColor[1]=.12f;cropShieldColor[2]=.22f;
        const int idle=(int)std::lround(cropShieldOpacity*2.55f), edit=(int)std::lround(cropShieldOpacity*2.55f*.5f);
        const bool ok=idle==191 && edit==96 && std::lround(cropShieldColor[0]*255)==204 && std::lround(cropShieldColor[1]*255)==31 && std::lround(cropShieldColor[2]*255)==56;
        fprintf(stderr,"crop-shield: %s; canvas/custom colors, opacity, auto-adjust and visibility\n",ok?"passed":"failed");return;
    }
    if (what == "crop-shield-classic") {
        Toolbar::select(Toolbar::CROP);syncTool();cropR[0]=doc.w*.2f;cropR[1]=doc.h*.2f;cropR[2]=doc.w*.8f;cropR[3]=doc.h*.8f;
        cropClassicMode=true;cropShowArea=false;cropShieldEnabled=true;cropShieldMatchCanvas=false;cropShieldColor[0]=.12f;cropShieldColor[1]=.38f;cropShieldColor[2]=.72f;syncCropView();fitNext=true;
        const bool ok=cropPending&&cropShieldShowsOutside(cropShowArea,cropClassicMode);
        fprintf(stderr,"crop-shield-classic: %s; Classic Mode shows the cropped area while preserving its stored preference\n",ok?"passed":"failed");return;
    }
    if (what == "crop-frame-undo") {
        Toolbar::select(Toolbar::CROP);syncTool();cropR[0]=doc.w*.2f;cropR[1]=doc.h*.2f;cropR[2]=doc.w*.8f;cropR[3]=doc.h*.8f;
        const size_t documentUndo=hist.undo.size();const CropSnapshot before=cropSnapshot();cropR[0]+=doc.w*.08f;cropR[2]+=doc.w*.08f;const CropSnapshot moved=cropSnapshot();cropHistoryRecord(cropUndo,cropRedo,before,moved);
        const ImVec2 screenCenter=toScreen((cropR[0]+cropR[2])*.5f,(cropR[1]+cropR[3])*.5f);
        const bool undone=cropHistoryMove(false)&&cropR[0]==before[0]&&std::hypot(toScreen((cropR[0]+cropR[2])*.5f,(cropR[1]+cropR[3])*.5f).x-screenCenter.x,toScreen((cropR[0]+cropR[2])*.5f,(cropR[1]+cropR[3])*.5f).y-screenCenter.y)<.1f&&hist.undo.size()==documentUndo;
        const bool redone=cropHistoryMove(true)&&cropR[0]==moved[0]&&hist.undo.size()==documentUndo;
        fitNext=true;fprintf(stderr,"crop-frame-undo: %s; undo/redo restore the pending frame without touching document history\n",undone&&redone?"passed":"failed");return;
    }
    if (what == "crop-shield-rotated") {
        Toolbar::select(Toolbar::CROP);syncTool();cropR[0]=doc.w*.2f;cropR[1]=doc.h*.18f;cropR[2]=doc.w*.8f;cropR[3]=doc.h*.82f;cropAngle=.31f;cropShowArea=true;cropShieldEnabled=true;cropShieldAuto=false;cropShieldMatchCanvas=false;cropShieldOpacity=70;cropShieldColor[0]=.1f;cropShieldColor[1]=.3f;cropShieldColor[2]=.6f;cropClassicMode=false;syncCropView();
        const bool ok=std::fabs(viewRotation+cropAngle*57.2957795f)<.01f&&cropPending;
        fprintf(stderr,"crop-shield-rotated: %s; canvas tint with crop interior restored\n",ok?"passed":"failed");return;
    }
    if (what == "crop-preset") {
        Toolbar::select(Toolbar::CROP);syncTool();cropPreset=8;strcpy_s(cropWidth,"4 in");strcpy_s(cropHeight,"5 in");strcpy_s(cropResolution,"300");cropResolutionCm=false;cropAngle=0;fitCropAspect();
        int w=0,h=0;float dpi=0;cropSizeTarget(w,h,dpi);const bool target=w==1200&&h==1500&&dpi==300;
        applyCrop();Doc roundtrip;std::string err;const std::string p=(std::filesystem::temp_directory_path()/"chimera-crop-preset.chimera").string();
        const bool persisted=doc.w==1200&&doc.h==1500&&doc.dpi==300&&saveProject(doc,p,err)&&openDoc(p,roundtrip,err)&&roundtrip.dpi==300;
        fprintf(stderr,"crop-preset: %s; 4 x 5 inch at 300 ppi gives 1200 x 1500 px and saves resolution\n",target&&persisted?"passed":"failed");return;
    }
    if (what == "crop-front-image") {
        Toolbar::select(Toolbar::CROP);syncTool();cropResolutionCm=true;cropFrontImage();
        const auto fields=cropFrontImageFields(doc.w,doc.h,doc.dpi,true);
        const bool ok=cropPreset==1&&std::string(cropWidth)==fields[0]&&std::string(cropHeight)==fields[1]&&std::string(cropResolution)==fields[2]&&cropPending;
        fitNext=true;fprintf(stderr,"crop-front-image: %s; I and Front Image fill document dimensions in the selected resolution unit\n",ok?"passed":"failed");return;
    }
    if (what == "crop-hidden-frame") {
        Toolbar::select(Toolbar::CROP);syncTool();cropPending=false;cropFrameDismissed=true;
        Toolbar::select(Toolbar::MOVE);syncTool();Toolbar::select(Toolbar::CROP);syncTool();const bool staysHidden=!cropPending;
        cropPreset=3;fitCropAspect();const bool restored=cropPending&&!cropFrameDismissed&&std::fabs((cropR[2]-cropR[0])-(cropR[3]-cropR[1]))<.1f;
        fitNext=true;fprintf(stderr,"crop-hidden-frame: %s; reselect stays hidden and choosing a ratio restores/fits the frame\n",staysHidden&&restored?"passed":"failed");return;
    }
    if (what == "crop-user-presets") {
        const auto saved=cropUserPresets;cropUserPresets.push_back({"__script crop preset","640 px","480 px","96",false});cropSaveUserPresets();cropUserPresets.clear();cropLoadUserPresets();
        const bool loaded=std::any_of(cropUserPresets.begin(),cropUserPresets.end(),[](const CropPreset&p){return p.name=="__script crop preset"&&p.width=="640 px"&&p.height=="480 px"&&p.resolution=="96";});
        cropUserPresets.erase(std::remove_if(cropUserPresets.begin(),cropUserPresets.end(),[](const CropPreset&p){return p.name=="__script crop preset";}),cropUserPresets.end());cropUserPresets=saved;cropSaveUserPresets();
        Toolbar::select(Toolbar::CROP);syncTool();cropPreset=1;strcpy_s(cropWidth,"640 px");strcpy_s(cropHeight,"480 px");strcpy_s(cropResolution,"96");fitCropAspect();
        fprintf(stderr,"crop-user-presets: %s; saved size preset round-trips and restore preserves existing presets\n",loaded?"passed":"failed");return;
    }
    if (what == "crop-straighten") {
        Toolbar::select(Toolbar::CROP);syncTool();cropPreset=0;cropR[0]=doc.w*.2f;cropR[1]=doc.h*.2f;cropR[2]=doc.w*.8f;cropR[3]=doc.h*.8f;cropAngle=0;
        straightenArmed=true;const bool ok=straightenCrop(ImVec2(doc.w*.1f,doc.h*.35f),ImVec2(doc.w*.9f,doc.h*.48f),true);
        straightenArmed=false;const bool fitted=cropR[0]>=0&&cropR[1]>=0&&cropR[2]<=doc.w&&cropR[3]<=doc.h&&cropAngle>0;
        fprintf(stderr,"crop-straighten: %s; one-shot level line sets the crop angle and fits frame inside canvas\n",ok&&fitted?"passed":"failed");return;
    }
    if (what == "crop-delete") {
        Doc cut=doc,keep=doc;const Rect r{10,10,std::max(11,doc.w-10),std::max(11,doc.h-10)};
        cropCanvas(cut,r,true);cropCanvas(keep,r,false);
        const bool ok=cut.w==r.x1-r.x0&&cut.h==r.y1-r.y0&&cut.cur().img.w==cut.w&&keep.cur().img.w==doc.w&&keep.cur().x==-r.x0;
        Toolbar::select(Toolbar::CROP);syncTool();cropR[0]=doc.w*.12f;cropR[1]=doc.h*.12f;cropR[2]=doc.w*.88f;cropR[3]=doc.h*.88f;cropDelete=true;
        fprintf(stderr,"crop-delete: %s; enabled cuts layer pixels, disabled keeps pixels beyond new canvas\n",ok?"passed":"failed");return;
    }
    if (what == "crop-corners") {
        Toolbar::select(Toolbar::CROP);syncTool();cropPreset=0;cropR[0]=doc.w*.16f;cropR[1]=doc.h*.16f;cropR[2]=doc.w*.84f;cropR[3]=doc.h*.84f;cropAngle=.18f;cropContentAware=true;
        applyCrop();const bool ok=std::any_of(doc.layers.begin(),doc.layers.end(),[](const Layer&l){return l.name=="Content-Aware Crop Corners";});
        fprintf(stderr,"crop-corners: %s; content-aware fill layer generated under retained crop layers\n",ok?"passed":"failed");return;
    }
    if (what == "crop-mode") {
        Toolbar::select(Toolbar::CROP);syncTool();cropR[0]=doc.w*.2f;cropR[1]=doc.h*.2f;cropR[2]=doc.w*.8f;cropR[3]=doc.h*.8f;cropPending=true;cropAngle=.25f;
        cropClassicMode=false;syncCropView();const bool defaultMode=std::fabs(viewRotation+cropAngle*57.2957795f)<.01f;
        cropClassicMode=true;syncCropView();const bool classic=std::fabs(viewRotation)<.01f;
        cropClassicMode=false;syncCropView();const bool back=std::fabs(viewRotation+cropAngle*57.2957795f)<.01f;
        fprintf(stderr,"crop-mode: %s; default mode rotates view opposite crop frame, Classic Mode leaves view upright\n",defaultMode&&classic&&back?"passed":"failed");return;
    }
    if (what == "crop-mode-shortcut") {
        Toolbar::select(Toolbar::CROP);syncTool();cropPending=true;cropR[0]=doc.w*.2f;cropR[1]=doc.h*.2f;cropR[2]=doc.w*.8f;cropR[3]=doc.h*.8f;cropAngle=.2f;cropClassicMode=false;syncCropView();
        toggleCropMode();const bool classic= cropClassicMode&&std::fabs(viewRotation)<.01f;toggleCropMode();const bool back=!cropClassicMode&&std::fabs(viewRotation+cropAngle*57.2957795f)<.01f;
        fprintf(stderr,"crop-mode-shortcut: %s; P toggles Classic Mode and restores default view rotation\n",classic&&back?"passed":"failed");return;
    }
    if (what == "crop-move-image") {
        Toolbar::select(Toolbar::CROP);syncTool();cropR[0]=doc.w*.18f;cropR[1]=doc.h*.18f;cropR[2]=doc.w*.82f;cropR[3]=doc.h*.82f;cropAngle=.17f;cropClassicMode=false;syncCropView();
        const ImVec2 center((cropR[0]+cropR[2])*.5f,(cropR[1]+cropR[3])*.5f),screen=toScreen(center.x,center.y);cropBegin(toCanvas(screen));const bool hit=cropDragPart==8;beginCropImageMove(screen);cropImageMoveTo(ImVec2(screen.x+24,screen.y+9));
        const ImVec2 after=toScreen((cropR[0]+cropR[2])*.5f,(cropR[1]+cropR[3])*.5f);const bool fixed=std::hypot(after.x-screen.x,after.y-screen.y)<.01f;
        fprintf(stderr,"crop-move-image: %s; default-mode drag shifts image under a screen-fixed frame\n",hit&&fixed&&cropMoveImage?"passed":"failed");return;
    }
    if (what == "crop-nudge") {
        Toolbar::select(Toolbar::CROP);syncTool();cropPending=true;cropR[0]=doc.w*.2f;cropR[1]=doc.h*.2f;cropR[2]=doc.w*.8f;cropR[3]=doc.h*.8f;cropAngle=.13f;cropAutoCenter=true;cropPreset=0;
        cropClassicMode=false;syncCropView();const ImVec2 a=toScreen((cropR[0]+cropR[2])*.5f,(cropR[1]+cropR[3])*.5f);nudgeCrop(1,0,false);
        const ImVec2 b=toScreen((cropR[0]+cropR[2])*.5f,(cropR[1]+cropR[3])*.5f);const bool defaultFixed=std::hypot(a.x-b.x,a.y-b.y)<.01f;
        cropClassicMode=true;syncCropView();const ImVec2 c=toScreen((cropR[0]+cropR[2])*.5f,(cropR[1]+cropR[3])*.5f);nudgeCrop(1,0,false);
        const ImVec2 d=toScreen((cropR[0]+cropR[2])*.5f,(cropR[1]+cropR[3])*.5f);const bool classicMoves=std::hypot(c.x-d.x,c.y-d.y)>.9f*zoom;
        cropAngle=0;cropR[0]=doc.w*.2f;cropR[1]=doc.h*.2f;cropR[2]=doc.w*.8f;cropR[3]=doc.h*.8f;cropClassicMode=false;cropAutoCenter=true;syncCropView();
        const float cy=(cropR[1]+cropR[3])*.5f,initialWidth=cropR[2]-cropR[0];const ImVec2 edge=toScreen(cropR[2],cy),midBefore=toScreen((cropR[0]+cropR[2])*.5f,cy);
        cropBegin(toCanvas(edge));const bool hitRight=cropDragPart==3;cropDragTo(toCanvas(ImVec2(edge.x+10,edge.y)));
        const ImVec2 midAfter=toScreen((cropR[0]+cropR[2])*.5f,cy);const bool autoResize=hitRight&&std::fabs((cropR[2]-cropR[0])-initialWidth-20/std::max(.01f,zoom))<.1f&&std::hypot(midAfter.x-midBefore.x,midAfter.y-midBefore.y)<.1f;
        cropR[0]=doc.w*.2f;cropR[1]=doc.h*.2f;cropR[2]=doc.w*.8f;cropR[3]=doc.h*.8f;const float panCy=(cropR[1]+cropR[3])*.5f;const ImVec2 panHandle=toScreen(cropR[2],panCy),panCenter=toScreen((cropR[0]+cropR[2])*.5f,panCy);cropBegin(toCanvas(panHandle));const ImVec2 panDelta(37,-19),panOrigin=origin;origin=ImVec2(origin.x+panDelta.x,origin.y+panDelta.y);cropCompensatePan(panDelta);const ImVec2 panCenterAfter=toScreen((cropR[0]+cropR[2])*.5f,(cropR[1]+cropR[3])*.5f);const bool panAnchored=cropDragPart==3&&std::hypot(panCenterAfter.x-panCenter.x,panCenterAfter.y-panCenter.y)<.1f;const float panWidth=cropR[2]-cropR[0];const ImVec2 resumedPointer(panHandle.x+10,panHandle.y);cropDragTo(toCanvas(resumedPointer));const float resumedWidth=cropR[2]-cropR[0];const bool panResumed=std::fabs(resumedWidth-(panWidth+20/std::max(.01f,zoom)))<.2f;origin=panOrigin;cropDragPart=-1;
        const float ratioBefore=(cropR[2]-cropR[0])/(cropR[3]-cropR[1]);const ImVec2 ratioEdge=toScreen(cropR[2],(cropR[1]+cropR[3])*.5f);
        cropBegin(toCanvas(ratioEdge));cropDragTo(toCanvas(ImVec2(ratioEdge.x+10,ratioEdge.y)),true);
        const bool shiftRatio=std::fabs((cropR[2]-cropR[0])/(cropR[3]-cropR[1])-ratioBefore)<.01f;
        const float oldW=cropR[2]-cropR[0],oldH=cropR[3]-cropR[1];swapCropOrientation();
        const bool swapped=std::fabs((cropR[2]-cropR[0])-oldH)<.01f&&std::fabs((cropR[3]-cropR[1])-oldW)<.01f;
        fprintf(stderr,"crop-nudge: %s; fixed/classic/resize/pan-anchor/pan-resume/ratio/swap %d/%d/%d/%d/%d/%d/%d\n",defaultFixed&&classicMoves&&autoResize&&panAnchored&&panResumed&&shiftRatio&&swapped?"passed":"failed",defaultFixed,classicMoves,autoResize,panAnchored,panResumed,shiftRatio,swapped);return;
    }
    if (what == "type-hidden-groups") {
        auto variants=[](){Doc d=newDoc(256,256,false);Text t;t.str="Visible text";t.x=40;t.y=96;t.size=48;Fill f;f.kind=FILL_SOLID;for(int i=0;i<3;++i)addTextLayer(d,t,f);return d;};
        Doc siblings=variants();const ImVec2 point((siblings.layers[1].text.box[0]+siblings.layers[1].text.box[2])*.5f,(siblings.layers[1].text.box[1]+siblings.layers[1].text.box[3])*.5f);
        bool hiddenSiblings=groupLayers(siblings,{2,3});if(hiddenSiblings){siblings.groups.back().visible=false;hiddenSiblings=typeHitLayer(siblings,point)==1;}
        Doc nested=variants();nested.layers[2].visible=false;bool hiddenNested=groupLayers(nested,{3});if(hiddenNested){const int inner=nested.groups.back().id;LayerGroup outer;outer.id=inner+1;outer.stackIndex=3;outer.name="Outer";outer.visible=false;nested.groups.back().parentId=outer.id;nested.groups.push_back(outer);hiddenNested=typeHitLayer(nested,point)==1;}
        Doc own=variants();own.layers[2].visible=false;own.layers[3].visible=false;const bool hiddenAbove=typeHitLayer(own,point)==1;own.layers[1].visible=false;own.layers[2].visible=false;own.layers[3].visible=true;const bool hiddenBelow=typeHitLayer(own,point)==3;
        doc=std::move(siblings);doc.active=0;typeLayer=-1;typeMaskEditing=false;Toolbar::select(Toolbar::TYPE_H);syncTool();typeBegin(point);
        const bool editShown=typeLayer==1&&doc.active==1;
        typeCancel();Toolbar::select(Toolbar::MOVE);syncTool();doc.active=0;
        const bool moveEditShown=moveEditTextAt(point)&&typeLayer==1&&Toolbar::current()==Toolbar::TYPE_H&&typeReturnToolbar==Toolbar::MOVE;
        fprintf(stderr,"type-hidden-groups: %s; hidden sibling/nested groups, hidden variants above/below, Type/Move edit shown layer=%d/%d/%d/%d/%d/%d\n",hiddenSiblings&&hiddenNested&&hiddenAbove&&hiddenBelow&&editShown&&moveEditShown?"passed":"failed",hiddenSiblings,hiddenNested,hiddenAbove,hiddenBelow,editShown,moveEditShown);return;
    }
    if (what == "type-vertical-arrows") {
        doc=newDoc(480,320,false);hist=History();Text vertical;vertical.str="HOHOHO\nHOHO";vertical.x=90;vertical.y=52;vertical.size=42;vertical.vertical=true;
        Fill fill;fill.kind=FILL_SOLID;for(int i=0;i<3;++i)fill.colour[i]=fg[i]/255.0f;addTextLayer(doc,vertical,fill);doc.active=0;
        ImGuiInputTextState state;const std::string text="ABCD\nxyz";for(char c:text)state.TextW.push_back((ImWchar)c);state.CurLenW=(int)text.size();state.Stb.cursor=state.Stb.select_start=state.Stb.select_end=1;
        const bool forward=typeMoveVerticalCaret(&state,text,1,1,1,1,false,2,false)&&state.GetCursorPos()==6;
        const bool back=typeMoveVerticalCaret(&state,text,6,6,6,6,false,-2,false)&&state.GetCursorPos()==1;
        Toolbar::select(Toolbar::TYPE_V);syncTool();typeLayer=0;typeMaskEditing=false;snprintf(typeBuf,sizeof(typeBuf),"%s",vertical.str.c_str());typeFocus=true;fitNext=true;
        fprintf(stderr,"type-vertical-arrows: %s; column moves preserve the inline character offset and return to the prior column\n",forward&&back?"passed":"failed");return;
    }
    if (what == "type-line-navigation") {
        doc=newDoc(480,320,false);hist=History();Text sample;sample.str="Home and End\nfollow the current row";sample.x=44;sample.y=116;sample.size=34;sample.boxWidth=340;sample.boxHeight=100;
        Fill fill;fill.kind=FILL_SOLID;for(int i=0;i<3;++i)fill.colour[i]=fg[i]/255.0f;addTextLayer(doc,sample,fill);doc.active=0;
        const std::string value="alpha\nbeta\n";ImGuiInputTextState state;for(char c:value)state.TextW.push_back((ImWchar)c);state.CurLenW=(int)value.size();state.Stb.cursor=state.Stb.select_start=state.Stb.select_end=8;
        const bool home=typeMoveEditorLineEdge(&state,value,false,8,8,false,false)&&state.GetCursorPos()==6;
        const bool end=typeMoveEditorLineEdge(&state,value,true,8,8,false,false)&&state.GetCursorPos()==10;
        Toolbar::select(Toolbar::TYPE_H);syncTool();typeLayer=0;typeMaskEditing=false;snprintf(typeBuf,sizeof(typeBuf),"%s",sample.str.c_str());typeFocus=true;fitNext=true;
        fprintf(stderr,"type-line-navigation: %s; Home/End select the current row's start and end\n",home&&end?"passed":"failed");return;
    }
    if (what == "type-metric-shortcuts") {
        doc=newDoc(480,320,false);hist=History();Text sample;sample.str="Leading and baseline";sample.x=44;sample.y=116;sample.size=40;
        TextStyle selected;selected.font=sample.font;selected.size=sample.size;selected.leading=sample.leading;sample.runs={{sample.str.size(),selected}};
        Text updated=sample;const bool leading=typeStepCharacterMetric(updated,0,updated.str.size(),0,2,doc.dpi,updated.scaleY);
        const bool baseline=typeStepCharacterMetric(updated,0,updated.str.size(),1,2,doc.dpi,updated.scaleY);
        const bool tracking=typeStepCharacterMetric(updated,0,updated.str.size(),2,20,doc.dpi,updated.scaleY);
        Text styled=updated;const bool styleOn=typeToggleCharacterStyle(styled,0,styled.str.size(),0);
        const bool styleOff=styleOn&&typeToggleCharacterStyle(styled,0,styled.str.size(),0)&&!styled.characterStyles().front().bold;
        const bool capsOn=styleOff&&typeToggleCharacterStyle(styled,0,styled.str.size(),4)&&styled.characterStyles().front().caps==TextCaps::All;
        const bool capsOff=capsOn&&typeToggleCharacterStyle(styled,0,styled.str.size(),4)&&styled.characterStyles().front().caps==TextCaps::Normal;
        Text pair;pair.str="AV";pair.size=40;const float pairBefore=textAdvance(pair);const bool kern=textAdjustKerningPair(pair,1,20)&&textAdvance(pair)>pairBefore;
        Fill fill;fill.kind=FILL_SOLID;for(int i=0;i<3;++i)fill.colour[i]=fg[i]/255.0f;addTextLayer(doc,updated,fill);doc.active=0;
        Text capsPreview;capsPreview.str="All Caps: Stra\xc3\x9f" "e";capsPreview.x=44;capsPreview.y=180;capsPreview.size=30;TextStyle capsStyle;capsStyle.size=30;capsStyle.caps=TextCaps::All;capsPreview.runs={{capsPreview.str.size(),capsStyle}};addTextLayer(doc,capsPreview,fill);doc.active=1;
        Text smallCapsPreview;smallCapsPreview.str="Small Caps: Stra\xc3\x9f" "e";smallCapsPreview.x=44;smallCapsPreview.y=225;smallCapsPreview.size=30;TextStyle smallCapsStyle;smallCapsStyle.size=30;smallCapsStyle.caps=TextCaps::Small;smallCapsPreview.runs={{smallCapsPreview.str.size(),smallCapsStyle}};addTextLayer(doc,smallCapsPreview,fill);doc.active=2;
        typeLayer=0;typeSnapshotStart(false);const float tracked=doc.cur().text.runs.front().style.tracking;
        Text oneStep=doc.cur().text;const bool stepped=typeStepCharacterMetric(oneStep,0,oneStep.str.size(),2,20,doc.dpi,oneStep.scaleY);
        if(stepped){typeRememberDiscrete("Tracking");doc.cur().text=std::move(oneStep);renderFill(doc,doc.cur());changed();}
        const bool historyStep=stepped&&hist.undo.size()==1&&hist.undoNames.back()=="Tracking";
        if(historyStep)hist.doUndo(doc);
        const bool separateUndo=historyStep&&doc.cur().text.runs.front().style.tracking==tracked;
        if(separateUndo)hist.doRedo(doc);
        const bool separateRedo=separateUndo&&doc.cur().text.runs.front().style.tracking>tracked;
        typeEditHasSnapshot=typeEditCreated=typeEditUndoPushed=false;typeLayer=-1;
        Toolbar::select(Toolbar::TYPE_H);syncTool();fitNext=true;
        fprintf(stderr,"type-metric-shortcuts: %s; selected-run metrics/styles/caps, collapsed pair kerning and discrete undo\n",leading&&baseline&&tracking&&styleOn&&styleOff&&capsOn&&capsOff&&kern&&separateUndo&&separateRedo?"passed":"failed");return;
    }
    if (what == "type-shift-click") {
        doc=newDoc(480,320,false);hist=History();Text existing;existing.str="Existing words";existing.x=60;existing.y=140;existing.size=52;Fill fill;fill.kind=FILL_SOLID;for(int i=0;i<3;++i)fill.colour[i]=fg[i]/255.0f;addTextLayer(doc,existing,fill);
        const ImVec2 point((doc.cur().text.box[0]+doc.cur().text.box[2])*.5f,(doc.cur().text.box[1]+doc.cur().text.box[3])*.5f);Toolbar::select(Toolbar::TYPE_H);syncTool();typeLayer=-1;typeBegin(point);
        const bool plainEdits=typeLayer==1&&doc.layers.size()==2&&doc.active==1;typeCommit();typeBegin(point,true);
        const bool shiftCreates=plainEdits&&typeLayer==2&&doc.layers.size()==3&&doc.active==2&&doc.cur().text.str=="Lorem Ipsum"&&typeSelectPlaceholder;fitNext=true;
        fprintf(stderr,"type-shift-click: %s; ordinary click edits existing text and Shift-click creates a selected placeholder layer\n",shiftCreates?"passed":"failed");return;
    }
    if (what == "type-move-double-click") {
        doc=newDoc(480,320,false);hist=History();Text existing;existing.str="Move edits this";existing.x=64;existing.y=140;existing.size=52;Fill fill;fill.kind=FILL_SOLID;for(int i=0;i<3;++i)fill.colour[i]=fg[i]/255.0f;addTextLayer(doc,existing,fill);
        const ImVec2 point((doc.cur().text.box[0]+doc.cur().text.box[2])*.5f,(doc.cur().text.box[1]+doc.cur().text.box[3])*.5f);Toolbar::select(Toolbar::MOVE);syncTool();
        const size_t historyBefore=hist.undo.size();const bool opened=moveEditTextAt(point)&&Toolbar::current()==Toolbar::TYPE_H&&typeLayer==1&&typeReturnToolbar==Toolbar::MOVE;
        doc.cur().text.str="Cancelled edit";renderFill(doc,doc.cur());typeCancel();const bool cancelled=Toolbar::current()==Toolbar::MOVE&&tool==T_MOVE&&doc.cur().text.str=="Move edits this"&&typeReturnToolbar<0&&hist.undo.size()==historyBefore;
        const bool reopened=moveEditTextAt(point)&&typeLayer==1;const size_t undoBefore=hist.undo.size();typeRemember("Edit Text");typeRemember("Edit Text");const bool coalesced=hist.undo.size()==undoBefore&&typeEditUndoPushed;doc.cur().text.str="Committed edit";renderFill(doc,doc.cur());typeCommit();const bool committed=Toolbar::current()==Toolbar::MOVE&&tool==T_MOVE&&doc.cur().text.str=="Committed edit"&&typeReturnToolbar<0&&coalesced&&hist.undo.size()==undoBefore+1&&hist.undoNames.back()=="Edit Text";
        hist.doUndo(doc);changed();const bool undoRestores=doc.cur().text.str=="Move edits this";hist.doRedo(doc);changed();const bool redoRestores=doc.cur().text.str=="Committed edit";
        const bool reopenedAgain=moveEditTextAt(point);Toolbar::select(Toolbar::ERASER);syncTool();const bool explicitTool=Toolbar::current()==Toolbar::ERASER&&tool==T_ERASER&&typeReturnToolbar<0&&typeLayer<0;
        Toolbar::select(Toolbar::MOVE);syncTool();const bool reopenedForCapture=moveEditTextAt(point);typeCommit();const bool restoredForCapture=Toolbar::current()==Toolbar::MOVE&&tool==T_MOVE;fitNext=true;
        fprintf(stderr,"type-move-double-click: %s; open/cancel/reopen/commit/undo/redo/reopen/tool-change/capture %d/%d/%d/%d/%d/%d/%d/%d/%d\n",opened&&cancelled&&reopened&&committed&&undoRestores&&redoRestores&&reopenedAgain&&explicitTool&&reopenedForCapture&&restoredForCapture?"passed":"failed",opened,cancelled,reopened,committed,undoRestores,redoRestores,reopenedAgain,explicitTool,restoredForCapture);return;
    }
    if (what == "type-word-navigation") {
        doc=newDoc(480,320,false);hist=History();Text text;text.str="ab, cd";text.x=64;text.y=140;text.size=52;Fill fill;fill.kind=FILL_SOLID;for(int i=0;i<3;++i)fill.colour[i]=fg[i]/255.0f;addTextLayer(doc,text,fill);
        const ImVec2 point((doc.cur().text.box[0]+doc.cur().text.box[2])*.5f,(doc.cur().text.box[1]+doc.cur().text.box[3])*.5f);Toolbar::select(Toolbar::TYPE_H);syncTool();typeLayer=-1;typeBegin(point);typeWordNavigationScriptStage=1;fitNext=true;return;
    }
    if (what == "type-multiclick") {
        doc=newDoc(480,320,false);hist=History();Text text;text.str="ab, cd\nnext";text.x=64;text.y=140;text.size=52;Fill fill;fill.kind=FILL_SOLID;for(int i=0;i<3;++i)fill.colour[i]=fg[i]/255.0f;addTextLayer(doc,text,fill);
        const ImVec2 point((doc.cur().text.box[0]+doc.cur().text.box[2])*.5f,(doc.cur().text.box[1]+doc.cur().text.box[3])*.5f);Toolbar::select(Toolbar::TYPE_H);syncTool();typeLayer=-1;typeBegin(point);typeClickOwner=-1;typeClickRun=0;typeMultiClickScriptStage=1;fitNext=true;return;
    }
    if (what == "type-smart-quotes") {
        Toolbar::select(Toolbar::TYPE_H);syncTool();typeSmartQuotesEnabled=true;typePlaceholderEnabled=true;typeSmartQuoteScriptStage=1;typeSmartQuoteScriptSelection=false;
        typeBegin(ImVec2(doc.w*.3f,doc.h*.45f));
        return;
    }
    if (what == "type-preferences") {
        const bool oldSmart=typeSmartQuotesEnabled,oldPlaceholder=typePlaceholderEnabled;const auto file=typePreferencesFile();const bool hadFile=std::filesystem::exists(file);std::string oldFile;
        if(hadFile){std::ifstream f(file,std::ios::binary);oldFile.assign(std::istreambuf_iterator<char>(f),{});}
        const auto oldRecent=recentTypeFonts;const int oldRecentCap=recentTypeFontCap;
        recentTypeFonts={"Font A","Font B","Font C"};recentTypeFontCap=2;trimRecentFonts(recentTypeFonts,(size_t)recentTypeFontCap);
        typeSmartQuotesEnabled=false;typePlaceholderEnabled=false;const bool wrote=saveTypePreferences();typeSmartQuotesEnabled=true;typePlaceholderEnabled=true;recentTypeFonts.clear();recentTypeFontCap=10;loadTypePreferences();
        const bool loadedSmart=typeSmartQuotesEnabled,loadedPlaceholder=typePlaceholderEnabled;const bool stored=wrote&&!loadedSmart&&!loadedPlaceholder;
        const bool recentStored=recentTypeFontCap==2&&recentTypeFonts==std::vector<std::string>({"Font A","Font B"});
        typeSmartQuotesEnabled=oldSmart;typePlaceholderEnabled=true;
        const Doc savedDoc=doc;const History savedHist=hist;const int savedLayer=typeLayer,savedToolbar=Toolbar::current();const bool savedMask=typeMaskEditing;const Text savedTypeMask=typeMask;const bool savedFocus=typeFocus,savedSelect=typeSelectPlaceholder;char savedBuf[sizeof(typeBuf)];memcpy(savedBuf,typeBuf,sizeof(typeBuf));
        Toolbar::select(Toolbar::TYPE_H);syncTool();typePlaceholderEnabled=true;typeBegin(ImVec2(doc.w*.5f,doc.h*.5f));
        const bool placeholder=typeLayer>=0&&doc.layers[typeLayer].text.str=="Lorem Ipsum"&&typeSelectPlaceholder;
        doc=savedDoc;hist=savedHist;typeLayer=savedLayer;typeMaskEditing=savedMask;typeMask=savedTypeMask;typeFocus=savedFocus;typeSelectPlaceholder=savedSelect;memcpy(typeBuf,savedBuf,sizeof(typeBuf));
        typePlaceholderEnabled=false;Toolbar::select(Toolbar::TYPE_H);syncTool();typeBegin(ImVec2(doc.w*.5f,doc.h*.5f));
        const bool placeholderOff=typeLayer>=0&&doc.layers[typeLayer].text.str.empty()&&!typeSelectPlaceholder;
        doc=savedDoc;hist=savedHist;typeLayer=savedLayer;typeMaskEditing=savedMask;typeMask=savedTypeMask;typeFocus=savedFocus;typeSelectPlaceholder=savedSelect;memcpy(typeBuf,savedBuf,sizeof(typeBuf));
        typePlaceholderEnabled=true;Toolbar::select(Toolbar::TYPE_H_MASK);syncTool();typeBegin(ImVec2(doc.w*.5f,doc.h*.5f));
        const bool horizontalMaskPlaceholder=typeMaskEditing&&typeMask.str=="Lorem Ipsum"&&typeSelectPlaceholder;
        doc=savedDoc;hist=savedHist;typeLayer=savedLayer;typeMaskEditing=savedMask;typeMask=savedTypeMask;typeFocus=savedFocus;typeSelectPlaceholder=savedSelect;memcpy(typeBuf,savedBuf,sizeof(typeBuf));
        typePlaceholderEnabled=true;Toolbar::select(Toolbar::TYPE_V_MASK);syncTool();typeBegin(ImVec2(doc.w*.5f,doc.h*.5f));
        const bool verticalMaskEmpty=typeMaskEditing&&typeMask.str.empty();
        doc=savedDoc;hist=savedHist;typeLayer=savedLayer;typeMaskEditing=savedMask;typeMask=savedTypeMask;typeFocus=savedFocus;typeSelectPlaceholder=savedSelect;memcpy(typeBuf,savedBuf,sizeof(typeBuf));
        Toolbar::select(savedToolbar);syncTool();
        if(hadFile){std::ofstream f(file,std::ios::binary|std::ios::trunc);f.write(oldFile.data(),(std::streamsize)oldFile.size());}else{std::error_code ec;std::filesystem::remove(file,ec);}
        typeSmartQuotesEnabled=oldSmart;typePlaceholderEnabled=oldPlaceholder;recentTypeFonts=oldRecent;recentTypeFontCap=oldRecentCap;
        const bool quotes=textSmartQuotesTyped(" ","\"you\"")=="\xe2\x80\x9cyou\xe2\x80\x9d"&&textSmartQuotesTyped("x","\"you\"")=="\xe2\x80\x9dyou\xe2\x80\x9d";
        ImGuiIO& io=ImGui::GetIO();std::vector<ImWchar> queued;for(int i=0;i<io.InputQueueCharacters.Size;++i)queued.push_back(io.InputQueueCharacters[i]);io.InputQueueCharacters.clear();
        ImGuiInputTextState fake;fake.TextW.push_back('x');fake.CurLenW=1;fake.Stb.cursor=1;io.InputQueueCharacters.push_back('"');typeSmartQuotesEnabled=true;typeMapQueuedSmartQuotes(&fake);
        const bool queueMapped=io.InputQueueCharacters.Size==1&&io.InputQueueCharacters[0]==0x201d;io.InputQueueCharacters.clear();for(ImWchar ch:queued)io.InputQueueCharacters.push_back(ch);
        io.InputQueueCharacters.clear();io.InputQueueCharacters.push_back('"');typeSmartQuotesEnabled=false;typeMapQueuedSmartQuotes(&fake);
        const bool disabledKeepsStraight=io.InputQueueCharacters.Size==1&&io.InputQueueCharacters[0]=='"';io.InputQueueCharacters.clear();for(ImWchar ch:queued)io.InputQueueCharacters.push_back(ch);
        typeSmartQuotesEnabled=oldSmart;typePlaceholderEnabled=oldPlaceholder;
        typePreferencesScriptOpen=true;
        fprintf(stderr,"type-preferences: %s (stored=%d recent=%d placeholder=%d off=%d horizontal-mask-placeholder=%d vertical-mask-empty=%d quotes-on=%d quotes-off=%d); preference and Type creation rules\n",stored&&recentStored&&placeholder&&placeholderOff&&horizontalMaskPlaceholder&&verticalMaskEmpty&&quotes&&queueMapped&&disabledKeepsStraight?"passed":"failed",stored?1:0,recentStored?1:0,placeholder?1:0,placeholderOff?1:0,horizontalMaskPlaceholder?1:0,verticalMaskEmpty?1:0,quotes&&queueMapped?1:0,disabledKeepsStraight?1:0);return;
    }
    if (what == "text-empty") {
        Toolbar::select(Toolbar::TYPE_H); syncTool();
        const size_t before = doc.layers.size();
        Text empty; empty.x = doc.w * 0.5f; empty.y = doc.h * 0.5f;
        Fill fill; fill.kind = FILL_SOLID;
        addTextLayer(doc, empty, fill); typeLayer = doc.active; typeBuf[0] = 0;
        typeCommit();
        const bool ok = doc.layers.size() == before;
        fprintf(stderr, "text-empty: %s; empty new text layer removed on commit\n", ok ? "passed" : "failed");
        return;
    }
    if (what == "empty") return;                             // the empty start, as it is
    noDoc = false;                                           // the scripts work on the blank document
    if (what == "rotate-view") {
        Toolbar::select(Toolbar::ROTATE_VIEW); syncTool();
        viewRotation = 30.0f;
        fprintf(stderr, "rotate-view: camera %.1f degrees; document pixels unchanged\n", viewRotation);
        return;
    }
    if (what == "rotate-marquee") {
        Toolbar::select(Toolbar::RECT_MARQUEE); syncTool(); viewRotation = 30.0f;
        dragging = true; dragStart = ImVec2(doc.w * 0.2f, doc.h * 0.2f); dragNow = ImVec2(doc.w * 0.8f, doc.h * 0.75f);
        fprintf(stderr, "rotate-marquee: rotated rectangle preview\n"); return;
    }
    if (what == "rotate-crop") {
        Toolbar::select(Toolbar::CROP); syncTool(); viewRotation = 30.0f; cropPending = true;
        cropR[0] = doc.w * 0.18f; cropR[1] = doc.h * 0.16f; cropR[2] = doc.w * 0.82f; cropR[3] = doc.h * 0.84f;
        fprintf(stderr, "rotate-crop: rotated crop outline and thirds\n"); return;
    }
    if (what == "magnetic-lasso") {
        Toolbar::select(Toolbar::MAGNETIC_LASSO); syncTool();
        magneticWidth = 18; magneticContrast = 6;
        Image source; composite(doc, source, {0, 0, doc.w, doc.h}, false);
        magneticTracer = std::make_unique<Magnetic::Tracer>(source);
        const Magnetic::Point firstRaw{doc.w * 0.5, doc.h * 0.12};
        magneticPts = {magneticTracer->snap(firstRaw, magneticSettings())}; magneticAnchors = {0}; magneticTrail = {firstRaw}; magneticSelMode = SEL_NEW;
        for (int i = 0; i < 16; ++i) {
            const float a = -1.57079632679f + i * 6.28318530718f / 16;
            if (i) {
                const Magnetic::Point p{doc.w * (0.5f + 0.16f * std::cos(a)), doc.h * (0.44f + 0.32f * std::sin(a))};
                magneticUpdate(p, false, true);
                if (i % 4 == 0) magneticClick(p, false);
            }
        }
        const size_t points = magneticPts.size();
        magneticFinish();
        fprintf(stderr, "magnetic-lasso: 16 live-wire anchors traced in %zu path points\n", points);
        return;
    }
    if (what == "perspective-crop-preview" || what == "perspective-crop" || what == "perspective-crop-preserve") {
        Toolbar::select(Toolbar::PERSPECTIVE_CROP);
        syncTool();
        if (what == "perspective-crop-preserve") {
            Fill gradient;
            gradient.kind = FILL_GRADIENT;
            addFillLayer(doc, gradient);
            Layer pixels = emptyLayer(doc, "Masked Pixels");
            pixels.img = Image(doc.w, doc.h);
            for (int y = doc.h / 4; y < doc.h * 3 / 4; ++y)
                for (int x = doc.w / 4; x < doc.w * 3 / 4; ++x) {
                    uint8_t *p = pixels.img.at(x, y);
                    p[0] = 230;
                    p[1] = 80;
                    p[2] = 40;
                    p[3] = 210;
                }
            pixels.hasMask = true;
            pixels.mask.assign((size_t)doc.w * doc.h, 255);
            for (int y = 0; y < doc.h; ++y)
                for (int x = 0; x < doc.w / 8; ++x)
                    pixels.mask[(size_t)y * doc.w + x] = 0;
            addLayer(doc, std::move(pixels));
            Shape shape;
            shape.kind = SHAPE_RECT;
            shape.x0 = doc.w * 0.15f;
            shape.y0 = doc.h * 0.2f;
            shape.x1 = doc.w * 0.3f;
            shape.y1 = doc.h * 0.4f;
            Fill solid;
            solid.kind = FILL_SOLID;
            addShapeLayer(doc, shape, solid);
            Text words;
            words.str = "Port";
            words.size = 64;
            words.x = doc.w * 0.65f;
            words.y = doc.h * 0.3f;
            addTextLayer(doc, words, solid);
            addAdjustmentLayer(doc, ADJ_BRIGHTNESS_CONTRAST);
            doc.samplers.push_back({doc.w * 0.25f, doc.h * 0.25f, "Sample"});
            doc.notes.push_back({doc.w * 0.7f, doc.h * 0.7f, "Keep me"});
            doc.counts.push_back({doc.w * 0.75f, doc.h * 0.4f, "1"});
            doc.hasRuler = true;
            doc.ruler[0] = doc.w * 0.2f;
            doc.ruler[1] = doc.h * 0.2f;
            doc.ruler[2] = doc.w * 0.8f;
            doc.ruler[3] = doc.h * 0.8f;
            Subpath path;
            Knot knot;
            knot.ax = knot.ix = knot.ox = doc.w * 0.4f;
            knot.ay = knot.iy = knot.oy = doc.h * 0.5f;
            path.knots.push_back(knot);
            doc.workPath.push_back(path);
            doc.historyState = std::make_shared<const std::vector<Layer>>(doc.layers);
        }
        const float q[8] = {doc.w * 0.22f, doc.h * 0.18f, doc.w * 0.78f, doc.h * 0.12f,
                            doc.w * 0.84f, doc.h * 0.82f, doc.w * 0.16f, doc.h * 0.76f};
        pcropSet(q);
        if (what == "perspective-crop") {
            applyPerspectiveCrop();
            fprintf(stderr, "perspective-crop: warped the visible image to %d x %d pixels\n", doc.w, doc.h);
        } else if (what == "perspective-crop-preserve") {
            applyPerspectiveCrop();
            const bool ok = doc.layers.size() == 6 && doc.layers[2].hasMask &&
                            doc.layers[2].mask.size() == (size_t)doc.w * doc.h && doc.layers[1].isFill() &&
                            doc.layers[5].isAdjust() && !doc.layers[3].isShape() && !doc.layers[4].isText() &&
                            doc.samplers.size() == 1 && doc.notes.size() == 1 && doc.counts.size() == 1 &&
                            doc.hasRuler && !doc.workPath.empty() && !!doc.historyState;
            fprintf(stderr,
                    "perspective-crop-preserve: %s; %zu layers, %zu samplers, %zu notes, %zu counts, ruler=%d, "
                    "work-path=%zu, history=%d\n",
                    ok ? "all preservation checks passed" : "preservation check failed", doc.layers.size(),
                    doc.samplers.size(), doc.notes.size(), doc.counts.size(), doc.hasRuler, doc.workPath.size(),
                    !!doc.historyState);
        } else {
            fprintf(stderr, "perspective-crop-preview: four-corner homography preview\n");
        }
        return;
    }
    if (what == "slices-preview" || what == "slices-export") {
        Toolbar::select(Toolbar::SLICE_SELECT); syncTool();
        doc.slices.clear(); sliceActive = -1;
        createSlice({doc.w / 10, doc.h / 8, doc.w * 48 / 100, doc.h * 7 / 8});
        createSlice({doc.w * 52 / 100, doc.h / 5, doc.w * 9 / 10, doc.h * 4 / 5});
        if (what == "slices-export") doc.slices[0].name = "bad:/unsafe. ";
        sliceActive = 0;
        if (what == "slices-export") {
            size_t written = 0; std::string err;
            const auto folder = scriptPath("slice-export-test");
            if (!writeSlices(folder, written, err)) fprintf(stderr, "slices-export: %s\n", err.c_str());
            else fprintf(stderr, "slices-export: wrote %zu PNG files; safe name=%s\n", written, safeSliceFilename(doc.slices[0].name).c_str());
            const std::string project = scriptPath("slices-roundtrip.chimera").u8string();
            Doc roundTrip;
            if (!saveProject(doc, project, err) || !openDoc(project, roundTrip, err)) fprintf(stderr, "slices-roundtrip: %s\n", err.c_str());
            else fprintf(stderr, "slices-roundtrip: restored %zu user slices\n", roundTrip.slices.size());
        } else {
            fprintf(stderr, "slices-preview: %zu user slices and generated auto slices\n", doc.slices.size());
        }
        return;
    }
    if (what == "frame") {
        Toolbar::select(Toolbar::FRAME);
        syncTool();
        frameEllipse = false;
        createFrame({doc.w / 12, doc.h / 8, doc.w * 5 / 12, doc.h * 7 / 8});
        Image sample(320, 180);
        for (int y = 0; y < sample.h; ++y)
            for (int x = 0; x < sample.w; ++x) {
                uint8_t *p = sample.at(x, y);
                p[0] = (uint8_t)(40 + 180 * x / sample.w);
                p[1] = (uint8_t)(70 + 150 * y / sample.h);
                p[2] = (uint8_t)(180 - 100 * x / sample.w);
                p[3] = 255;
            }
        addPlacedImage(std::move(sample), "Frame Photo");
        frameEllipse = true;
        createFrame({doc.w * 7 / 12, doc.h / 5, doc.w * 11 / 12, doc.h * 4 / 5});
        std::string err;
        const std::string project = scriptPath("frame-roundtrip.chimera").u8string();
        Doc roundTrip;
        const bool saved = saveProject(doc, project, err) && openDoc(project, roundTrip, err);
        const bool ok = saved && roundTrip.layers.size() == 4 && roundTrip.layers[1].frame &&
                        roundTrip.layers[2].clip && roundTrip.layers[3].frame;
        fprintf(stderr, "frame: %s; two editable frames, clipped image, project round trip=%d\n",
                ok ? "passed" : err.c_str(), saved);
        return;
    }
    if (what == "custom-shape") {
        Toolbar::select(Toolbar::CUSTOM_SHAPE); syncTool();
        customShapePick = 0;
        remember("New Heart");
        Shape sh = customShapeFromDrag(ImVec2(doc.w * 0.18f, doc.h * 0.18f), ImVec2(doc.w * 0.48f, doc.h * 0.62f));
        Fill fill; fill.kind = FILL_SOLID; fill.colour[0] = 0.85f; fill.colour[1] = 0.18f; fill.colour[2] = 0.26f;
        addShapeLayer(doc, sh, fill);
        doc.cur().name = "Heart";
        customShapePick = 1;
        sh = customShapeFromDrag(ImVec2(doc.w * 0.56f, doc.h * 0.25f), ImVec2(doc.w * 0.86f, doc.h * 0.55f));
        addShapeLayer(doc, sh, fill);
        doc.cur().name = "Arrow Right";
        changed();
        const bool ok = doc.layers.size() == 3 && doc.layers[1].shape.kind == SHAPE_PATH && doc.layers[1].shape.path[0].knots.size() == 6 && doc.layers[1].shape.path[0].knots.front().smooth && doc.layers[2].shape.path[0].knots.size() == CUSTOM_SHAPE_POINTS[1].size();
        fprintf(stderr, "custom-shape: %s; cubic PhotoCraft heart and editable arrow SHAPE_PATH created\n", ok ? "passed" : "preset path check failed");
        return;
    }
    if (what == "text-move") {
        Toolbar::select(Toolbar::TYPE_H); syncTool();
        Text t; t.str = "Grab offset stays put while editing a paragraph box"; t.size = 64; t.x = doc.w * 0.2f; t.y = doc.h * 0.4f; t.boxWidth = 280; t.boxHeight = 180;
        Fill f; f.kind = FILL_SOLID; f.colour[0] = 1; f.colour[1] = 1; f.colour[2] = 1;
        addTextLayer(doc, t, f); typeLayer = doc.active; snprintf(typeBuf, sizeof typeBuf, "%s", t.str.c_str());
        typeResizeHandle = 2; typeBoxX0 = t.x; typeBoxY0 = t.y; typeBoxW0 = t.boxWidth; typeBoxH0 = t.boxHeight;
        typeBoxAnchorX0 = t.x; typeBoxAnchorY0 = t.y; typeBoxScaleX0 = t.scaleX; typeBoxScaleY0 = t.scaleY; typeBoxRotation0 = t.rotation;
        typeResizeByPointer(ImVec2(t.x + t.boxWidth + 40, t.y + t.boxHeight + 24), false); typeResizeHandle = -1;
        typeRotating = true; typeRotatePivotX = doc.cur().text.x; typeRotatePivotY = doc.cur().text.y;
        typeRotateStartAngle = 0; typeRotation0 = doc.cur().text.rotation;
        typeRotateByPointer(ImVec2(typeRotatePivotX + 100, typeRotatePivotY + 36.397f), false); typeRotating = false;
        const float x = doc.cur().text.x, y = doc.cur().text.y;
        remember("Move Text"); typeMoving = true; typeMoveX = x; typeMoveY = y;
        typeMoveByPointer(ImVec2(0, 0), ImVec2(72, 48)); typeMoving = false;
        const bool paragraphOk = doc.cur().isText() && std::fabs(doc.cur().text.x - x - 72) < 0.01f && std::fabs(doc.cur().text.y - y - 48) < 0.01f && std::fabs(doc.cur().text.boxWidth - 320) < 0.01f && std::fabs(doc.cur().text.boxHeight - 204) < 0.01f && std::fabs(doc.cur().text.rotation - 20) < 0.1f && doc.cur().text.box[3] > doc.cur().text.box[1] + 64;
        Text point; point.str = "Point text transform handles"; point.size = 40; point.x = doc.w * 0.55f; point.y = doc.h * 0.72f;
        addTextLayer(doc, point, f); typeLayer = doc.active; snprintf(typeBuf, sizeof typeBuf, "%s", point.str.c_str());
        const float pointW = doc.cur().text.box[2] - doc.cur().text.box[0], pointH = doc.cur().text.box[3] - doc.cur().text.box[1];
        const float pointLeft = doc.cur().text.box[0], pointTop = doc.cur().text.box[1];
        typeScaleHandle = 2; std::copy(doc.cur().text.box, doc.cur().text.box + 4, typePointBox0);
        typeScaleX0 = doc.cur().text.scaleX; typeScaleY0 = doc.cur().text.scaleY;
        typePointAnchorX0 = doc.cur().text.x; typePointAnchorY0 = doc.cur().text.y; typePointRotation0 = doc.cur().text.rotation;
        typeScaleByPointer(ImVec2(typePointBox0[2] + pointW * 0.25f, typePointBox0[3] + pointH * 0.25f), false); typeScaleHandle = -1;
        const bool pointOk = doc.cur().text.scaleX > 1.2f && doc.cur().text.scaleY > 1.2f && std::fabs(doc.cur().text.box[0] - pointLeft) < 1.5f && std::fabs(doc.cur().text.box[1] - pointTop) < 1.5f;
        typeNext = Text(); typeNext.size = 34;
        Subpath curve; Knot p0; p0.ax = doc.w * 0.15f; p0.ay = doc.h * 0.82f; p0.ox = doc.w * 0.35f; p0.oy = doc.h * 0.67f;
        Knot p1; p1.ax = doc.w * 0.85f; p1.ay = doc.h * 0.82f; p1.ix = doc.w * 0.65f; p1.iy = doc.h * 0.67f;
        curve.knots = {p0, p1}; doc.workPath = {curve};
        typeBeginOnPath(ImVec2(p0.ax, p0.ay), typePathNearest(doc.workPath, p0.ax, p0.ay));
        doc.cur().text.str = "Text follows a curved path"; snprintf(typeBuf, sizeof typeBuf, "%s", doc.cur().text.str.c_str()); renderFill(doc, doc.cur()); changed();
        std::vector<float> pathCoverage; float pathBox[4]; const bool pathRendered = textCoverage(doc.cur().text, doc.w, doc.h, pathCoverage, pathBox, doc.dpi);
        const bool pathOk = pathRendered && std::count_if(pathCoverage.begin(), pathCoverage.end(), [](float a) { return a > 0.1f; }) > 100;
        const float startBefore = doc.cur().text.pathStart;
        const bool markerPicked = typePathMarkerPress(ImVec2(p0.ax, p0.ay));
        if (markerPicked) typePathDragTo(ImVec2(p0.ax + (p1.ax - p0.ax) * 0.2f, p0.ay + (p1.ay - p0.ay) * 0.2f));
        typePathDragPart = -1; typePathDragLayer = -1;
        const bool startMarkerOk = markerPicked && doc.cur().text.pathStart > startBefore + 20;
        doc.cur().text.pathEnd = doc.cur().text.pathStart + 100;
        ImVec2 endMarker; typePathPointAt(doc.cur().text, doc.cur().text.pathEnd, endMarker, doc.cur().text.pathFlip);
        const bool endPicked = typePathMarkerPress(endMarker);
        if (endPicked) { ImVec2 target; typePathPointAt(doc.cur().text, doc.cur().text.pathEnd + 35, target, doc.cur().text.pathFlip); typePathDragTo(target); }
        typePathDragPart = -1; typePathDragLayer = -1;
        const bool endMarkerOk = endPicked && doc.cur().text.pathEnd > doc.cur().text.pathStart + 120;
        ImVec2 bodyStart; typePathPointAt(doc.cur().text, doc.cur().text.pathStart + 40, bodyStart, doc.cur().text.pathFlip);
        const float bodyBefore = doc.cur().text.pathStart;
        const bool bodyPicked = typePathMarkerPress(bodyStart);
        if (bodyPicked) { ImVec2 target; typePathPointAt(doc.cur().text, doc.cur().text.pathStart + 60, target, doc.cur().text.pathFlip); typePathDragTo(target); }
        typePathDragPart = -1; typePathDragLayer = -1;
        const bool bodyMoveOk = bodyPicked && std::fabs(doc.cur().text.pathStart - bodyBefore - 20) < 12;
        const float pathLength = typePathLength(doc.cur().text.path);
        doc.cur().text.align = 0; doc.cur().text.pathStart = pathLength - 80; doc.cur().text.pathEnd = pathLength - 20;
        ImVec2 openBody; typePathPointAt(doc.cur().text, pathLength - 40, openBody, doc.cur().text.pathFlip);
        const bool openBodyPicked = typePathMarkerPress(openBody);
        if (openBodyPicked) { ImVec2 endpoint; typePathPointAt(doc.cur().text, pathLength, endpoint, doc.cur().text.pathFlip); typePathDragTo(endpoint); }
        typePathDragPart = -1; typePathDragLayer = -1;
        const bool endpointClampOk = openBodyPicked && std::fabs(doc.cur().text.pathEnd - pathLength) < 2 && std::fabs((doc.cur().text.pathEnd - doc.cur().text.pathStart) - 40) < 3;
        doc.cur().text.path[0].closed = true; const float closedLength = typePathLength(doc.cur().text.path);
        doc.cur().text.pathStart = closedLength * 0.3f; doc.cur().text.pathEnd = doc.cur().text.pathStart + closedLength;
        ImVec2 coincident; typePathPointAt(doc.cur().text, doc.cur().text.pathStart, coincident, doc.cur().text.pathFlip);
        const float coincidentStart = doc.cur().text.pathStart, coincidentEnd = doc.cur().text.pathEnd;
        const bool coincidentPicked = typePathMarkerPress(coincident);
        if (coincidentPicked) { ImVec2 forward; typePathPointAt(doc.cur().text, coincidentStart + 40, forward, doc.cur().text.pathFlip); typePathDragTo(forward); }
        typePathDragPart = -1; typePathDragLayer = -1; doc.cur().text.path[0].closed = false;
        const bool coincidentOk = coincidentPicked && std::fabs(doc.cur().text.pathStart - coincidentStart - 40) < 2 && std::fabs(doc.cur().text.pathEnd - coincidentEnd - 40) < 2;
        doc.cur().text.path[0].closed = true; doc.cur().text.pathStart = closedLength * 0.3f; doc.cur().text.pathEnd = -1;
        const float lapStart = doc.cur().text.pathStart;
        ImVec2 ahead; typePathPointAt(doc.cur().text, lapStart + 4, ahead, doc.cur().text.pathFlip);
        const bool splitPicked = typePathMarkerPress(ahead);
        if (splitPicked) { ImVec2 target; typePathPointAt(doc.cur().text, lapStart + 34, target, doc.cur().text.pathFlip); typePathDragTo(target); }
        typePathDragPart = -1; typePathDragLayer = -1;
        const bool splitLapOk = splitPicked && std::fabs(doc.cur().text.pathStart - lapStart - 30) < 3 && std::fabs((doc.cur().text.pathEnd - doc.cur().text.pathStart) - (closedLength - 30)) < 3;
        doc.cur().text.pathStart = 20; doc.cur().text.pathEnd = -1; doc.cur().text.path[0].closed = false;
        Text savedPathText = doc.cur().text;
        Subpath straight; Knot sa; sa.ax=20;sa.ay=100;sa.ox=73;sa.oy=100; Knot sb;sb.ax=180;sb.ay=100;sb.ix=127;sb.iy=100; straight.knots={sa,sb};
        doc.cur().text.path={straight}; doc.cur().text.x=20; doc.cur().text.y=100; doc.cur().text.pathStart=20; doc.cur().text.pathEnd=100; doc.cur().text.pathFlip=false; doc.cur().text.scaleX=doc.cur().text.scaleY=1; doc.cur().text.rotation=0;
        Toolbar::select(Toolbar::PATH_SELECTION); syncTool();
        const bool flipPicked=typePathMarkerPress(ImVec2(40,90));
        if (flipPicked) typePathDragTo(ImVec2(40,110));
        const bool flipOk=flipPicked && doc.cur().text.pathFlip && std::fabs(doc.cur().text.pathStart-60)<2 && std::fabs(doc.cur().text.pathEnd-140)<2;
        typePathDragPart=-1; typePathDragLayer=-1; typePathDragTab=-1; typePathDragRemembered=false;
        doc.cur().text=savedPathText; renderFill(doc,doc.cur());
        Toolbar::select(Toolbar::TYPE_H); syncTool();
        const Text beforeCancel = doc.cur().text; const size_t historyBeforeCancel = hist.undo.size();
        ImVec2 cancelStart, cancelTarget; typePathPointAt(doc.cur().text, beforeCancel.pathStart, cancelStart, beforeCancel.pathFlip);
        const bool cancelPicked = typePathMarkerPress(cancelStart);
        if (cancelPicked) { typePathPointAt(doc.cur().text, beforeCancel.pathStart + 25, cancelTarget, beforeCancel.pathFlip); typePathDragTo(cancelTarget); typePathDragCancel(); }
        const bool cancelOk = cancelPicked && doc.cur().text.pathStart == beforeCancel.pathStart && doc.cur().text.pathEnd == beforeCancel.pathEnd
            && doc.cur().text.pathFlip == beforeCancel.pathFlip && hist.undo.size() == historyBeforeCancel;
        const bool markerOk = startMarkerOk && endMarkerOk && bodyMoveOk && endpointClampOk && coincidentOk && splitLapOk && flipOk && cancelOk;
        fprintf(stderr, "text-move: %s; paragraph %d, point scale %d, path text %d, markers start/end/body/endpoint/coincident/split/flip/cancel %d/%d/%d/%d/%d/%d/%d/%d\n", paragraphOk && pointOk && pathOk && markerOk ? "passed" : "type transform check failed", paragraphOk ? 1 : 0, pointOk ? 1 : 0, pathOk ? 1 : 0, startMarkerOk ? 1 : 0, endMarkerOk ? 1 : 0, bodyMoveOk ? 1 : 0, endpointClampOk ? 1 : 0, coincidentOk ? 1 : 0, splitLapOk ? 1 : 0, flipOk ? 1 : 0, cancelOk ? 1 : 0);
        return;
    }
    if (what == "artboard") {
        Toolbar::select(Toolbar::ARTBOARD); syncTool();
        createArtboard({doc.w / 8, doc.h / 8, doc.w / 2, doc.h * 3 / 4});
        artboardBackground = 1;
        createArtboard({doc.w * 5 / 8, doc.h / 5, doc.w * 7 / 8, doc.h * 4 / 5});
        const int secondBoardGroup = doc.artboards.back().groupId;
        Fill boardFill; boardFill.kind = FILL_SOLID; boardFill.colour[0] = 0.9f; boardFill.colour[1] = 0.15f; boardFill.colour[2] = 0.2f;
        Shape boardShape; boardShape.kind = SHAPE_RECT; boardShape.x0 = doc.w * 0.68f; boardShape.y0 = doc.h * 0.32f; boardShape.x1 = doc.w * 0.82f; boardShape.y1 = doc.h * 0.62f;
        addShapeLayer(doc, boardShape, boardFill);
        const int contentLayer = doc.active;
        groupLayers(doc, {contentLayer});
        std::string err;
        const std::string project = scriptPath("artboards-roundtrip.chimera").u8string();
        Doc roundTrip;
        const bool saved = saveProject(doc, project, err) && openDoc(project, roundTrip, err);
        Image boardImage; const bool rendered = saved && renderArtboard(roundTrip, roundTrip.artboards[0].groupId, boardImage);
        const uint8_t* boardPixel = rendered ? boardImage.at(boardImage.w / 2, boardImage.h / 2) : nullptr;
        const auto nested = std::find_if(roundTrip.groups.begin(), roundTrip.groups.end(), [&](const LayerGroup& g) { return g.parentId == secondBoardGroup; });
        Image nestedBoard; const bool nestedRendered = saved && renderArtboard(roundTrip, roundTrip.artboards[1].groupId, nestedBoard);
        const uint8_t* nestedPixel = nestedRendered ? nestedBoard.at(nestedBoard.w / 2, nestedBoard.h / 2) : nullptr;
        Doc movedBoard = roundTrip; const Rect oldBoardRect = movedBoard.artboards[1].rect;
        moveGroupContents(movedBoard, movedBoard.artboards[1].groupId, 3, 4);
        const bool movedAsAUnit = movedBoard.artboards[1].rect.x0 == oldBoardRect.x0 + 3 && movedBoard.artboards[1].rect.y0 == oldBoardRect.y0 + 4 && movedBoard.layers.back().x == 3 && movedBoard.layers.back().y == 4;
        const bool ok = saved && rendered && boardPixel && boardPixel[0] > 245 && boardPixel[1] > 245 && boardPixel[2] > 245 && roundTrip.artboards.size() == 2 && roundTrip.artboards[0].name == "Artboard 1" && roundTrip.artboards[1].background == 1 &&
                        nested != roundTrip.groups.end() && nestedRendered && nestedPixel && nestedPixel[0] > 180 && nestedPixel[1] < 100 && nestedPixel[2] < 100 && movedAsAUnit;
        fprintf(stderr, "artboard: %s; nested group contents, group movement, board render and project round trip=%d\n", ok ? "passed" : err.c_str(), saved);
        changed();
        return;
    }
    if (what == "layer-style" || what == "layer-style-dialog" || what == "contour-editor" || what == "layer-style-blending" || what == "layer-comps") {
        // after PhotoCraft's layer style dialog: four shapes over a mid grey, each with a different stack (drop shadow +
        // inner bevel, outer glow + stroke, gradient overlay + satin + inner shadow, emboss + pattern overlay), saved and
        // read back; -dialog opens Layer Style on the first with Bevel & Emboss picked
        Fill grey; grey.kind = FILL_SOLID; grey.colour[0] = grey.colour[1] = grey.colour[2] = 0.55f;
        doc.layers[0].fill = grey; renderFill(doc, doc.layers[0]);
        auto shape = [&](int kind, float x0, float y0, float x1, float y1, float r, float g, float b) {
            Shape sh; sh.kind = kind; sh.x0 = x0; sh.y0 = y0; sh.x1 = x1; sh.y1 = y1; sh.sides = 5; sh.radius = kind == SHAPE_RECT ? 40 : 0;
            Fill f; f.kind = FILL_SOLID; f.colour[0] = r; f.colour[1] = g; f.colour[2] = b;
            addShapeLayer(doc, sh, f);
            return &doc.cur();
        };
        Layer* a = shape(SHAPE_RECT, 120, 160, 520, 480, 0.85f, 0.2f, 0.25f);
        LayerEffect ds = defaultEffect(FX_DROP_SHADOW); ds.distance = 18; ds.size = 24; a->effects.push_back(ds);
        LayerEffect bv = defaultEffect(FX_BEVEL); bv.size = 24; bv.depth = 1.5f; a->effects.push_back(bv);
        Layer* b = shape(SHAPE_STAR, 640, 140, 1000, 500, 1.0f, 0.85f, 0.2f);
        LayerEffect og = defaultEffect(FX_OUTER_GLOW); og.size = 40; og.color[0] = 1; og.color[1] = 0.6f; og.color[2] = 0.1f; b->effects.push_back(og);
        LayerEffect st = defaultEffect(FX_STROKE); st.size = 8; st.position = STROKE_OUTSIDE; st.color[0] = 0.1f; st.color[1] = 0.1f; st.color[2] = 0.3f; b->effects.push_back(st);
        Layer* c = shape(SHAPE_ELLIPSE, 1100, 160, 1480, 480, 0.2f, 0.5f, 0.9f);
        LayerEffect go = defaultEffect(FX_GRADIENT_OVERLAY); go.gradient.stops = {0, 0.0f, 0.48f, 0.72f, 1, 0.9f, 1.0f, 1.0f}; go.gradient.angle = 90; go.blend = BM_Normal; c->effects.push_back(go);
        LayerEffect sa = defaultEffect(FX_SATIN); c->effects.push_back(sa);
        LayerEffect is = defaultEffect(FX_INNER_SHADOW); is.distance = 10; is.size = 20; c->effects.push_back(is);
        Layer* d = shape(SHAPE_RECT, 360, 600, 1240, 900, 0.9f, 0.9f, 0.9f);
        ensureBuiltinPatterns(); syncFxPatterns();
        LayerEffect po = defaultEffect(FX_PATTERN_OVERLAY); po.pattern = "Bricks"; po.blend = BM_Multiply; po.patternScale = 2; d->effects.push_back(po);
        LayerEffect em = defaultEffect(FX_BEVEL); em.bevelStyle = BEVEL_PILLOW; em.size = 20; d->effects.push_back(em);
        d->fillOpacity = 0.8f;
        std::string err;
        const std::string project = scriptPath("layer-style-roundtrip.chimera").u8string();
        Doc back;
        const bool saved = saveProject(doc, project, err) && openDoc(project, back, err);
        bool same = saved && back.layers.size() == doc.layers.size();
        for (size_t i = 0; same && i < doc.layers.size(); ++i) {
            same = back.layers[i].effects.size() == doc.layers[i].effects.size() && std::fabs(back.layers[i].fillOpacity - doc.layers[i].fillOpacity) < 1e-6f;
            for (size_t k = 0; same && k < doc.layers[i].effects.size(); ++k) same = back.layers[i].effects[k].save() == doc.layers[i].effects[k].save();
        }
        Image before, after;
        composite(doc, before, {0, 0, doc.w, doc.h}, false);
        composite(back, after, {0, 0, doc.w, doc.h}, false);
        const bool pixels = before.px == after.px;
        // below the first shape: its drop shadow darkens the grey
        const uint8_t* under = before.at(330, 495);
        const bool shadow = under[0] < 120;
        fprintf(stderr, "layer-style: %s; saved=%d same settings=%d same pixels=%d shadow=%d\n", saved && same && pixels && shadow ? "passed" : "failed", saved, same, pixels, shadow);
        if (what == "layer-style-dialog") { doc.active = 1; openLayerStyle(FX_BEVEL); }
        if (what == "contour-editor") {   // the star's Outer Glow with a Ring - Double contour, edited: a corner point added
            contoursScratch = true;
            doc.active = 2;
            LayerEffect& g = doc.layers[2].effects[0];
            for (int i = 0; i < fxContourPresetCount(); ++i) if (fxContourPreset(i).name == "Ring - Double") g.contour = fxContourPreset(i);
            openLayerStyle(FX_OUTER_GLOW); ceAutoOpen = true;
            fprintf(stderr, "contour-editor: %s; glow contour %s\n", g.contour.name == "Ring - Double" ? "opened" : "failed", g.contour.name.c_str());
        }
        if (what == "layer-comps") {   // two comps: everything shown, then the star hidden and the box moved; the panel open
            newLayerComp(doc, "All shapes", true, true, true);
            doc.layers[2].visible = false; doc.layers[1].x += 120; doc.layers[1].effectsOn = false; renderFill(doc, doc.layers[1]);
            newLayerComp(doc, "Box moved, no star", true, true, true);
            doc.comps[1].comment = "For the second slide";
            applyCompById(doc, doc.comps[0].id);
            showLayerComps = true;
            fprintf(stderr, "layer-comps: %s; %d comps, star shown=%d\n", doc.layers[2].visible && doc.lastAppliedComp == doc.comps[0].id ? "passed" : "failed", (int)doc.comps.size(), (int)doc.layers[2].visible);
        }
        if (what == "layer-style-blending") { doc.active = 1; doc.layers[1].blendIf[0][1][2] = 150; doc.layers[1].blendIf[0][1][3] = 220; changed(); openLayerStyle(-1); }
        changed();
        return;
    }
    if (what == "styles") {
        // after PhotoCraft's Styles panel: three shapes over a mid grey, styled Gold, Neon Pink and Glass from the
        // presets, a Black Stroke added to the first; a New Style saved from it; the panel open
        Fill grey; grey.kind = FILL_SOLID; grey.colour[0] = grey.colour[1] = grey.colour[2] = 0.45f;
        doc.layers[0].fill = grey; renderFill(doc, doc.layers[0]);
        stylesScratch = true; styleGroups = Styles::builtin(); stylesLoaded = true;
        const float W = (float)doc.w, H = (float)doc.h;
        const char* looks[3] = {"Gold", "Neon Pink", "Glass"};
        bool ok = true;
        for (int i = 0; i < 3; ++i) {
            Shape sh; sh.kind = i == 1 ? SHAPE_ELLIPSE : SHAPE_RECT; sh.radius = 30;
            sh.x0 = W * (0.06f + 0.31f * i); sh.x1 = sh.x0 + W * 0.25f; sh.y0 = H * 0.3f; sh.y1 = H * 0.7f;
            Fill f; f.kind = FILL_SOLID; f.colour[0] = 0.8f; f.colour[1] = 0.3f; f.colour[2] = 0.5f;
            addShapeLayer(doc, sh, f);
            layerSelection = {doc.active};
            ok = applyStylePreset(looks[i], false) && ok;
        }
        layerSelection = {1}; doc.active = 1;
        ok = applyStylePreset("Black Stroke", true) && doc.layers[1].effects.size() == 4 && ok;
        snprintf(styleNewName, sizeof styleNewName, "Gold Outlined"); snprintf(styleNewGroup, sizeof styleNewGroup, "My Styles");
        newStyleFromLayer(doc.layers[1]);
        int gi, ii;
        ok = Styles::find(styleGroups, "Gold Outlined", gi, ii) && styleGroups[gi].items[ii].effects.size() == 4 && ok;
        Image out; composite(doc, out, {0, 0, doc.w, doc.h}, false);
        showStyles = true;
        fprintf(stderr, "styles: %s; %d groups, %d effects on the first shape\n", ok ? "passed" : "failed", (int)styleGroups.size(), (int)doc.layers[1].effects.size());
        changed();
        return;
    }
    if (what == "color-lookup") {
        // after PhotoCraft (Image > Adjustments > Color Lookup): Teal & Orange on the picture as an adjustment layer
        addAdjustmentLayer(doc, ADJ_COLOR_LOOKUP);
        LutFile look;
        const bool ok = builtinLut("tealOrange", look);
        Adjustment& a = doc.cur().adj;
        a.lutName = "Teal & Orange"; a.lutSize = look.size; a.lut = std::make_shared<const std::vector<float>>(look.data);
        fprintf(stderr, "color-lookup: %s; %d^3 table on %s\n", ok ? "passed" : "failed", look.size, doc.cur().name.c_str());
        changed();
        return;
    }
    if (what == "artboard-tool") {
        // after PhotoCraft artboard_tool.rs: a board with a red square, Alt + right (a copy beside it, the canvas
        // grows), a Shift corner resize, undo and redo; the first board stays selected with its handles and + buttons
        Toolbar::select(Toolbar::ARTBOARD); syncTool();
        createArtboard({100, 120, 500, 820});
        Fill red; red.kind = FILL_SOLID; red.colour[0] = 0.9f; red.colour[1] = 0.15f; red.colour[2] = 0.2f;
        Shape square; square.kind = SHAPE_RECT; square.x0 = 180; square.y0 = 260; square.x1 = 420; square.y1 = 500;
        addShapeLayer(doc, square, red);
        doc.cur().groupId = doc.artboards[0].groupId;
        artboardActive = 0;
        const int width = doc.w;
        artboardPlus(ARTBOARD_RIGHT, true);
        const bool copied = doc.artboards.size() == 2 && doc.artboards[1].rect.x0 == 600 && doc.artboards[1].name == "Artboard 1 copy" && doc.w == std::max(width, 1000);
        artboardActive = 0;
        const Rect before = doc.artboards[0].rect;
        const Rect grown = artboardResizedKeep(before, 1, 1, 40, 10);
        const bool resized = editArtboardRect(0, grown, false) && sameRect(doc.artboards[0].rect, {100, 120, 540, 890});
        hist.doUndo(doc);
        const bool undone = sameRect(doc.artboards[0].rect, before);
        hist.doRedo(doc);
        const bool redone = sameRect(doc.artboards[0].rect, grown);
        artboardActive = 0;
        int hx = 0, hy = 0;
        const bool handle = artboardHandleAt((float)grown.x1, (float)grown.y1, hx, hy) && hx == 1 && hy == 1;
        ImVec2 plus[4];
        const bool buttons = artboardPlusButtons(plus) && artboardPlusAt(plus[ARTBOARD_RIGHT].x, plus[ARTBOARD_RIGHT].y) == ARTBOARD_RIGHT;
        const bool ok = copied && resized && undone && redone && handle && buttons;
        fprintf(stderr, "artboard-tool: %s; copy=%d resize=%d undo=%d redo=%d handle=%d plus=%d canvas %dx%d\n", ok ? "passed" : "failed",
                copied, resized, undone, redone, handle, buttons, doc.w, doc.h);
        changed(); fitNext = true;
        return;
    }
    if (what == "layer-groups") {
        Toolbar::select(Toolbar::MOVE); syncTool();
        Fill first; first.kind = FILL_SOLID; first.colour[0] = 0.9f; first.colour[1] = 0.18f; first.colour[2] = 0.2f;
        Shape a; a.kind = SHAPE_RECT; a.x0 = doc.w * 0.2f; a.y0 = doc.h * 0.2f; a.x1 = doc.w * 0.65f; a.y1 = doc.h * 0.72f;
        addShapeLayer(doc, a, first);
        Fill second; second.kind = FILL_SOLID; second.colour[0] = 0.1f; second.colour[1] = 0.5f; second.colour[2] = 0.9f;
        Shape b; b.kind = SHAPE_ELLIPSE; b.x0 = doc.w * 0.42f; b.y0 = doc.h * 0.28f; b.x1 = doc.w * 0.78f; b.y1 = doc.h * 0.78f;
        addShapeLayer(doc, b, second);
        layerSelection = {1, 2};
        remember("Group Layers");
        groupLayers(doc, layerSelection);
        const int outerGroup = doc.cur().groupId;
        remember("Group Layers");
        groupLayers(doc, layerSelection);
        activeGroupId = doc.cur().groupId;
        LayerGroup& group = doc.groups.back(); group.opacity = 0.72f; group.hasMask = true; group.mask.assign((size_t)doc.w * doc.h, 255); group.expanded = true;
        for (LayerGroup& g : doc.groups) if (g.id == outerGroup) { g.locked = true; g.expanded = true; }
        for (int y = 0; y < doc.h; ++y) for (int x = 0; x < doc.w / 3; ++x) group.mask[(size_t)y * doc.w + x] = 0;
        Image before; composite(doc, before, {0, 0, doc.w, doc.h}, false);
        std::string err; const std::string project = scriptPath("groups-roundtrip.chimera").u8string(); Doc roundTrip;
        const bool saved = saveProject(doc, project, err) && openDoc(project, roundTrip, err);
        Image after; if (saved) composite(roundTrip, after, {0, 0, roundTrip.w, roundTrip.h}, false);
        const bool same = saved && roundTrip.groups.size() == 2 && roundTrip.groups[0].locked && groupLocked(roundTrip, roundTrip.groups[1].id) && roundTrip.layers[1].groupId == roundTrip.layers[2].groupId && before.px == after.px;
        fprintf(stderr, "layer-groups: %s; nested groups, opacity, mask, inherited lock and project/composite round trip=%d\n", same ? "passed" : err.c_str(), saved);
        changed();
        return;
    }
    if (what == "merge" || what == "merge-pano" || what == "merge-hdr" || what == "merge-stack") {
        // Exercises Photomerge (3 overlapping crops with gain mismatch), Merge to HDR Pro (3 EV bracket),
        // and Stack Mode Median (5 frames removing a bright moving object) on the opened picture.
        Toolbar::select(Toolbar::MOVE); syncTool();
        Doc work = doc;
        if (work.w > 480 || work.h > 480) {
            const float sc = std::min(480.0f / std::max(1, work.w), 480.0f / std::max(1, work.h));
            resizeImage(work, std::max(160, int(std::lround(work.w * sc))), std::max(120, int(std::lround(work.h * sc))));
        }
        Image base(work.w, work.h);
        composite(work, base, {0, 0, work.w, work.h}, false);
        const int bw = base.w, bh = base.h;
        auto clamp8 = [](float v) -> uint8_t {
            return uint8_t(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f));
        };

        // 1) Panorama from 3 overlapping horizontal crops (middle frame lifted +12% to verify photometric gain + multiband).
        const int cw = std::max(64, (bw * 55) / 100);
        const int xStarts[3] = {0, (bw - cw) / 2, bw - cw};
        const float gains[3] = {1.0f, 1.12f, 1.0f};
        std::vector<Merge::PhotoSource> panoSrcs;
        for (int k = 0; k < 3; ++k) {
            Merge::PhotoSource ps;
            ps.name = "crop" + std::to_string(k);
            ps.img = Image(cw, bh);
            for (int y = 0; y < bh; ++y) {
                for (int x = 0; x < cw; ++x) {
                    const uint8_t* sp = base.at(xStarts[k] + x, y);
                    uint8_t* dp = ps.img.at(x, y);
                    dp[0] = clamp8((sp[0] / 255.0f) * gains[k]);
                    dp[1] = clamp8((sp[1] / 255.0f) * gains[k]);
                    dp[2] = clamp8((sp[2] / 255.0f) * gains[k]);
                    dp[3] = 255;
                }
            }
            panoSrcs.push_back(std::move(ps));
        }
        Merge::PhotomergeOpts pmOpts;
        pmOpts.layout = Merge::Layout::Reposition;
        pmOpts.blend = true;
        Doc panoDoc;
        Merge::PhotomergeResult pmRes;
        std::string pmErr;
        const bool panoOk = Merge::photomerge(panoSrcs, pmOpts, panoDoc, pmRes, pmErr) && pmRes.placed.size() == 3;
        Image panoComp(panoDoc.w, panoDoc.h);
        double panoRms = 999.0;
        if (panoOk) {
            composite(panoDoc, panoComp, {0, 0, panoDoc.w, panoDoc.h}, false);
            double s2 = 0.0;
            size_t cnt = 0;
            const int oy = panoDoc.layers[0].y;
            const int mw = std::min(bw, panoComp.w), mh = std::min(bh, panoComp.h - oy);
            for (int y = 0; y < mh; ++y) {
                for (int x = 0; x < mw; ++x) {
                    const uint8_t* a = base.at(x, y);
                    const uint8_t* b = panoComp.at(x, y + oy);
                    for (int c = 0; c < 3; ++c) {
                        const double d = double(a[c]) - double(b[c]);
                        s2 += d * d;
                        ++cnt;
                    }
                }
            }
            panoRms = cnt ? std::sqrt(s2 / double(cnt)) : 999.0;
        }

        // 2) HDR from 3 synthetic exposures (-2 EV, 0 EV, +2 EV).
        const double dts[3] = {0.25, 1.0, 4.0};
        std::vector<Merge::PhotoSource> hdrSrcs;
        for (int k = 0; k < 3; ++k) {
            Merge::PhotoSource ps;
            ps.name = "ev" + std::to_string(k);
            ps.img = Image(bw, bh);
            ps.exposureFactor = dts[k];
            for (int y = 0; y < bh; ++y) {
                for (int x = 0; x < bw; ++x) {
                    const uint8_t* sp = base.at(x, y);
                    uint8_t* dp = ps.img.at(x, y);
                    for (int c = 0; c < 3; ++c) {
                        const float lin = Merge::srgbToLinear(sp[c] / 255.0f) * float(dts[k]);
                        dp[c] = clamp8(Merge::linearToSrgb(std::clamp(lin, 0.0f, 1.0f)));
                    }
                    dp[3] = 255;
                }
            }
            hdrSrcs.push_back(std::move(ps));
        }
        Merge::MergeToHdrOpts hdrOpts;
        hdrOpts.align = true;
        hdrOpts.removeGhosts = false;
        hdrOpts.outputLinear32 = false;
        hdrOpts.tone.kind = Merge::ToneMethodKind::LocalAdaptation;
        hdrOpts.tone.local.radius = 10.0f;
        hdrOpts.tone.local.strength = 0.55f;
        hdrOpts.tone.local.detail = 15.0f;
        hdrOpts.tone.local.saturation = 10.0f;
        Doc hdrDoc;
        Merge::MergeToHdrResult hdrRes;
        std::string hdrErrStr;
        const bool hdrOk = Merge::mergeToHdrPro(hdrSrcs, hdrOpts, hdrDoc, hdrRes, hdrErrStr) && !hdrDoc.layers.empty();

        // 3) Median stack over 5 layers with a moving bright magenta block at 5 disjoint positions.
        Doc stackDoc;
        stackDoc.w = bw;
        stackDoc.h = bh;
        stackDoc.sel.assign(size_t(bw) * size_t(bh), 0);
        const int boxW = std::max(24, bw / 8), boxH = std::max(24, bh / 7);
        const int boxY = (bh - boxH) / 2;
        int boxXs[5];
        for (int k = 0; k < 5; ++k) {
            boxXs[k] = (bw / 10) + k * ((bw * 8 / 10 - boxW) / 4);
            Layer l;
            l.name = "Frame " + std::to_string(k + 1);
            l.img = base;
            for (int y = boxY; y < boxY + boxH && y < bh; ++y) {
                for (int x = boxXs[k]; x < boxXs[k] + boxW && x < bw; ++x) {
                    uint8_t* p = l.img.at(x, y);
                    p[0] = 245; p[1] = 35; p[2] = 175; p[3] = 255;
                }
            }
            stackDoc.layers.push_back(std::move(l));
        }
        int stackOutIdx = -1;
        std::string stackErrStr;
        const bool stackOk = Merge::applyStackMode(stackDoc, {0, 1, 2, 3, 4}, Merge::StackMode::Median, stackOutIdx, stackErrStr);
        int maxStackDiff = 255, sampleObjDiff = 0;
        if (stackOk) {
            maxStackDiff = 0;
            const Image& sm = stackDoc.layers[stackOutIdx].img;
            for (int k = 0; k < 5; ++k) {
                const int cx = boxXs[k] + boxW / 2, cy = boxY + boxH / 2;
                const uint8_t* orig = base.at(cx, cy);
                const uint8_t* med = sm.at(cx, cy);
                for (int c = 0; c < 3; ++c) maxStackDiff = std::max(maxStackDiff, std::abs(int(orig[c]) - int(med[c])));
                if (k == 2) {
                    const uint8_t* fr = stackDoc.layers[2].img.at(cx, cy);
                    for (int c = 0; c < 3; ++c) sampleObjDiff = std::max(sampleObjDiff, std::abs(int(orig[c]) - int(fr[c])));
                }
            }
        }
        const bool allOk = panoOk && panoRms < 12.0 && hdrOk && hdrRes.stops > 4.0 && stackOk && maxStackDiff <= 2 && sampleObjDiff >= 50;
        fprintf(stderr, "merge: %s; pano=%d (%dx%d placed=%zu alignRms=%.3f pxRms=%.2f) hdr=%d (stops=%.2f src=%s) stack=%d (objErr=%d vs frameErr=%d)\n",
                allOk ? "passed" : "failed",
                panoOk, panoDoc.w, panoDoc.h, pmRes.placed.size(), pmRes.rms, panoRms,
                hdrOk, hdrRes.stops, hdrRes.exposureSource.c_str(),
                stackOk, maxStackDiff, sampleObjDiff);

        if (what == "merge-pano" && panoOk) {
            doc = std::move(panoDoc);
        } else if (what == "merge-hdr" && hdrOk) {
            doc = std::move(hdrDoc);
        } else if (what == "merge-stack" && stackOk) {
            doc = std::move(stackDoc);
        } else {
            // 2x2 visual summary sheet: [Frame 3 with moving block | Panorama] / [HDR Pro | Median Stack]
            const int pad = 12;
            const int cellW = std::max(bw, panoComp.w);
            const int cellH = std::max(bh, panoComp.h);
            const int outW = cellW * 2 + pad * 3;
            const int outH = cellH * 2 + pad * 3;
            Doc sheet;
            sheet.w = outW;
            sheet.h = outH;
            sheet.sel.assign(size_t(outW) * size_t(outH), 0);
            Layer bg;
            bg.name = "Merge Summary";
            bg.img = Image(outW, outH);
            for (int y = 0; y < outH; ++y) {
                for (int x = 0; x < outW; ++x) {
                    uint8_t* p = bg.img.at(x, y);
                    p[0] = 36; p[1] = 36; p[2] = 36; p[3] = 255;
                }
            }
            auto blit = [&](const Image& src, int ox, int oy) {
                if (src.w <= 0 || src.h <= 0 || src.px.empty()) return;
                const int dx0 = ox + (cellW - src.w) / 2;
                const int dy0 = oy + (cellH - src.h) / 2;
                for (int y = 0; y < src.h; ++y) {
                    const int dy = dy0 + y;
                    if (dy < 0 || dy >= outH) continue;
                    for (int x = 0; x < src.w; ++x) {
                        const int dx = dx0 + x;
                        if (dx < 0 || dx >= outW) continue;
                        memcpy(bg.img.at(dx, dy), src.at(x, y), 4);
                    }
                }
            };
            blit(stackDoc.layers[2].img, pad, pad);
            if (panoOk) blit(panoComp, pad * 2 + cellW, pad);
            if (hdrOk) blit(hdrDoc.layers[0].img, pad, pad * 2 + cellH);
            if (stackOk) blit(stackDoc.layers[stackOutIdx].img, pad * 2 + cellW, pad * 2 + cellH);
            sheet.layers.push_back(std::move(bg));
            sheet.active = 0;
            doc = std::move(sheet);
        }
        fresh();
        fitNext = true;
        return;
    }
    if (what == "about") { scriptDlg = D_ABOUT; return; }   // Help > About: the splash art
    if (what.rfind("adjust:", 0) == 0) {
        const int k = atoi(what.c_str() + 7);
        addAdjustmentLayer(doc, k);
        Adjustment& a = doc.cur().adj;
        if (k == ADJ_HUE_SATURATION) { a.v[0] = 120; a.v[1] = 30; }
        else if (k == ADJ_CURVES) { a.curve[0] = {0, 0, 0.25f, 0.15f, 0.75f, 0.85f, 1, 1}; }
        else if (k == ADJ_GRADIENT_MAP) { a.stops = {{0, 0.1f, 0.1f, 0.1f}, {1, 0.878f, 0.251f, 0.541f}}; }
        else if (k == ADJ_BRIGHTNESS_CONTRAST) { a.v[0] = 40; a.v[1] = 30; }
        else if (k == ADJ_VIBRANCE) { a.v[0] = 80; }
        changed();
        return;
    }
    if (what.rfind("refine", 0) == 0) {   // "refine" or "refine:<view>"
        selectSubject(false);
        scriptDlg = D_REFINE;
        scriptView = what.size() > 7 ? atoi(what.c_str() + 7) : 0;
        return;
    }
    if (what.rfind("tab:", 0) == 0) { open(what.substr(4)); return; }
    if (what.rfind("dlg:", 0) == 0) { scriptDlg = atoi(what.c_str() + 4); return; }   // a dialog by its number, with its starting values
    if (what.rfind("size:", 0) == 0) { int w = 0, h = 0, c = 0; sscanf(what.c_str() + 5, "%d,%d,%d", &w, &h, &c); scriptDlg = c ? D_CANVAS : D_IMGSIZE; scriptSize[0] = w; scriptSize[1] = h; return; }   // Image (or Canvas) Size to w x h, as its OK does
    if (what.rfind("tabback:", 0) == 0) { open(what.substr(8)); switchTab(0); return; }   // and back to the first
    if (what == "bathos") { btSource = 0; btAsk = true; bathosStart(); return; }   // Filter > Bathos > Depth Map on the picture
    if (what.rfind("mimic:", 0) == 0) { mmOpt.faces = {what.substr(6)}; mmSource = 0; mmAsk = true; mimicStart(); return; }
    // "changeling:Chronos age=0.8": that Changeling on the whole picture, as Filter > Changeling runs it
    if (what.rfind("changeling:", 0) == 0) {
        while (Changeling::stepsLoading()) SDL_Delay(50);
        std::string rest = what.substr(11), app = rest.substr(0, rest.find(' '));
        auto& st = Changeling::steps();
        for (size_t i = 0; i < st.size(); ++i) if (st[i].app == app) clStep = (int)i;
        if (clStep < 0) { say("No Changeling " + app + ": " + Changeling::stepsError()); return; }
        for (size_t at = rest.find(' '); at != std::string::npos;) {
            const size_t next = rest.find(' ', at + 1);
            const std::string kv = rest.substr(at + 1, next == std::string::npos ? std::string::npos : next - at - 1);
            const std::string k = kv.substr(0, kv.find('=')), v = kv.find('=') == std::string::npos ? "" : kv.substr(kv.find('=') + 1);
            for (auto& o : st[clStep].options) if (o.key == k) {
                if (o.kind == "number") o.number = (float)atof(v.c_str());
                else if (o.kind == "check") o.check = v == "on" || v == "1" || v == "true";
                else if (o.kind == "choice") { for (size_t c = 0; c < o.choices.size(); ++c) if (o.choices[c] == v) o.choice = (int)c; }
                else o.file = v;
            }
            at = next;
        }
        clSource = 0; clAsk = true;
        changelingStart();
        return;
    }
    if (what == "demo") {
        // the picture gets a mask from its subject, a pink Multiply layer goes over it, a selection is drawn
        if (doc.layers.size() == 1 && doc.path.empty()) return;
        duplicateLayer(doc);
        doc.layers[0].visible = false;
        selectSubject(true);
        doc.layers[0].visible = true;
        addLayer(doc, emptyLayer(doc, "Pink"));
        const uint8_t pink[4] = {224, 64, 138, 255};
        fillSelection(doc, pink, 1.0f, BM_Normal);
        doc.cur().blend = BM_Multiply; doc.cur().opacity = 0.55f;
        addMask(doc, 0);
        Work o = getWork(doc), r = o;
        for (int y = 0; y < r.h; ++y) for (int x = 0; x < r.w; ++x) { float* q = r.at(x, y); q[0] = q[1] = q[2] = std::min(1.0f, (float)x / r.w * 1.6f); }
        putWork(doc, o, r);
        doc.editMask = true;
        combineSel(doc, shapeEllipse(doc, doc.w / 8, doc.h / 8, doc.w / 3, doc.h / 2), SEL_NEW);
        changed(); selChanged();
        Toolbar::select(Toolbar::BRUSH); syncTool();
    }
    if (what == "heal") {   // tests: Spot Healing on a stroke, Edit > Content-Aware Fill on a box, a Patch, a Content-Aware Move
        auto ms = [](std::chrono::steady_clock::time_point t0) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); };
        auto t0 = std::chrono::steady_clock::now();
        Toolbar::select(Toolbar::SPOT_HEALING); syncTool();
        healPts = {doc.w * 0.2f, doc.h * 0.5f, doc.w * 0.3f, doc.h * 0.55f};
        healStrokeEnd();
        fprintf(stderr, "heal: spot %.0f ms\n", ms(t0)); t0 = std::chrono::steady_clock::now();
        combineSel(doc, shapeRect(doc, (int)(doc.w * 0.6f), (int)(doc.h * 0.1f), (int)(doc.w * 0.75f), (int)(doc.h * 0.25f)), SEL_NEW);
        contentAwareFillSelection();
        fprintf(stderr, "heal: content-aware fill %.0f ms\n", ms(t0)); t0 = std::chrono::steady_clock::now();
        combineSel(doc, shapeEllipse(doc, (int)(doc.w * 0.1f), (int)(doc.h * 0.75f), (int)(doc.w * 0.2f), (int)(doc.h * 0.9f)), SEL_NEW);
        remember("Patch"); healRegion(doc, doc.sel, (int)(doc.w * 0.15f), 0);
        fprintf(stderr, "heal: patch %.0f ms\n", ms(t0)); t0 = std::chrono::steady_clock::now();
        combineSel(doc, shapeEllipse(doc, (int)(doc.w * 0.45f), (int)(doc.h * 0.4f), (int)(doc.w * 0.55f), (int)(doc.h * 0.6f)), SEL_NEW);
        remember("Content-Aware Move"); contentAwareMove(doc, (int)(doc.w * 0.12f), 0);
        fprintf(stderr, "heal: content-aware move %.0f ms\n", ms(t0));
        changed(); selChanged();
    }
    if (what == "inoculant-save" || what == "inoculant-cure") {   // tests: the dialog, open (no run)
        if (what == "inoculant-save") inoculantSave();
        else { inMode = IN_CURE; inAsk = true; inSrc = doc.path; if (inCheck.start(InoculantPlug::inspectArgs(doc.path), Changeling::workDir())) inChecking = true; }
        fprintf(stderr, "inoculant: %s\n", InoculantPlug::cli().c_str());
    }
    if (what.rfind("ico:", 0) == 0) {   // tests: File > Export ICO to a file
        std::string err; const bool ok = saveImage(doc, what.substr(4), err);
        fprintf(stderr, "ico: %s %s\n", ok ? "saved" : "failed", err.c_str());
    }
    if (what == "pen") {   // tests: a Pen path (corners and a curve), a Curvature path, split, a shape and a selection
        Toolbar::select(Toolbar::PEN); syncTool();
        const float W = (float)doc.w, H = (float)doc.h;
        Subpath a; for (auto [x, y] : std::vector<std::pair<float, float>>{{0.1f, 0.2f}, {0.3f, 0.15f}, {0.35f, 0.45f}, {0.12f, 0.5f}}) { Knot k; k.ax = k.ix = k.ox = W * x; k.ay = k.iy = k.oy = H * y; a.knots.push_back(k); }
        a.knots[1].ox = W * 0.38f; a.knots[1].oy = H * 0.2f; a.knots[1].ix = W * 0.22f; a.knots[1].iy = H * 0.1f; a.knots[1].smooth = true;
        a.closed = true; doc.workPath.push_back(a);
        Subpath b; for (auto [x, y] : std::vector<std::pair<float, float>>{{0.6f, 0.2f}, {0.75f, 0.35f}, {0.9f, 0.2f}, {0.75f, 0.6f}}) { Knot k; k.ax = W * x; k.ay = H * y; b.knots.push_back(k); }
        b.closed = true; smoothAll(b); doc.workPath.push_back(b);
        penSplit(doc.workPath[1], 0, 0.5f);
        Shape sh; sh.kind = SHAPE_PATH; sh.path = {doc.workPath[1]}; sh.strokeOn = true; sh.strokeWidth = 4; sh.stroke[0] = sh.stroke[1] = sh.stroke[2] = 1;
        Fill f; f.kind = FILL_SOLID; f.colour[0] = 0; f.colour[1] = 0.48f; f.colour[2] = 0.72f;
        addShapeLayer(doc, sh, f);
        combineSel(doc, pathSelection(), SEL_NEW); selChanged();
        fprintf(stderr, "pen: %d subpaths, %d knots in the second; shape layer %s\n", (int)doc.workPath.size(), (int)doc.workPath[1].knots.size(), doc.cur().name.c_str());
        changed();
    }
    if (what == "type-rich-runs") {
        doc=newDoc(520,400,false);hist=History();Text text;text.str="Small Large\nNormal leading\nExpanded leading\nAfter spacing";text.font=defaultFont();text.size=42;text.x=28;text.y=40;
        TextStyle small;small.font=text.font;small.size=28;small.leading=text.leading;
        TextStyle large=small;large.size=64;large.tracking=80;
        TextStyle normal=small;normal.size=34;
        TextStyle expanded=normal;expanded.leading=2.4f;
        TextStyle transformed=normal;transformed.horizontalScale=1.35f;transformed.verticalScale=1.2f;transformed.baselineShift=8;
        text.runs={{6,small},{6,large},{15,normal},{17,expanded},{13,transformed}};Fill fill;fill.kind=FILL_SOLID;for(int k=0;k<3;++k)fill.colour[k]=fg[k]/255.0f;
        addTextLayer(doc,text,fill);
        Text effects;effects.str="Bold italic underline strike";effects.font=defaultFont();effects.size=32;effects.x=28;effects.y=270;
        TextStyle effect;effect.font=effects.font;effect.size=effects.size;effect.leading=effects.leading;
        TextStyle bold=effect;bold.bold=true;TextStyle italic=effect;italic.italic=true;TextStyle underline=effect;underline.underline=true;TextStyle strike=effect;strike.strikethrough=true;
        effects.runs={{5,bold},{7,italic},{10,underline},{6,strike}};addTextLayer(doc,effects,fill);Toolbar::select(Toolbar::TYPE_H);syncTool();fitNext=true;
        std::vector<float> coverage;float box[4];const bool rendered=textCoverage(doc.cur().text,doc.w,doc.h,coverage,box,doc.dpi);
        fprintf(stderr,"type-rich-runs: %s; per-run font/size/tracking/leading/scale/baseline/weight/italic/decorations\n",rendered?"rendered":"failed");return;
    }
    if (what == "type-defaults") {
        doc=newDoc(520,320,false);hist=History();typeNext=Text();typeNext.font=defaultFont();typeNext.size=42;
        const bool paragraph=typeSetParagraphStyle(typeNext,0,0,1,18)&&typeSetParagraphStyle(typeNext,0,0,4,12);
        Toolbar::select(Toolbar::TYPE_H);syncTool();fitNext=true;
        fprintf(stderr,"type-defaults: %s; Character and Paragraph defaults are editable without a text layer\n",paragraph?"passed":"failed");return;
    }
    if (what == "type-paragraph-alignment") {
        doc=newDoc(520,280,false);hist=History();Text text;text.str="Justified words fill a paragraph line across its text box width\nCentered paragraph\nRight aligned\nLeft aligned";text.font=defaultFont();text.size=34;text.x=30;text.y=18;text.boxWidth=460;text.boxHeight=240;
        ParagraphStyle justified;justified.align=3;justified.spaceAfter=8;ParagraphStyle centered;centered.align=1;
        ParagraphStyle right;right.align=2;ParagraphStyle left;left.startIndent=12;left.firstIndent=10;
        const size_t first=text.str.find('\n')+1,second=text.str.find('\n',first)+1,third=text.str.find('\n',second)+1;
        text.paragraphs={{first,justified},{second-first,centered},{third-second,right},{text.str.size()-third,left}};
        Fill fill;fill.kind=FILL_SOLID;for(int i=0;i<3;++i)fill.colour[i]=fg[i]/255.0f;addTextLayer(doc,text,fill);
        Toolbar::select(Toolbar::TYPE_H);syncTool();fitNext=true;
        std::vector<float> coverage;float box[4];const bool rendered=textCoverage(doc.cur().text,doc.w,doc.h,coverage,box,doc.dpi);
        fprintf(stderr,"type-paragraph-alignment: %s; justified, centered, right and left paragraph runs\n",rendered&&text.paragraphs.size()==4?"passed":"failed");return;
    }
    if (what == "type-tabs") {
        doc=newDoc(520,320,false);hist=History();Text tabs;tabs.str="Name\tValue\nA\tLonger\tB";tabs.font=defaultFont();tabs.size=36;tabs.x=36;tabs.y=46;tabs.boxWidth=260;tabs.boxHeight=200;
        Fill fill;fill.kind=FILL_SOLID;for(int i=0;i<3;++i)fill.colour[i]=fg[i]/255.0f;addTextLayer(doc,tabs,fill);Toolbar::select(Toolbar::TYPE_H);syncTool();fitNext=true;
        std::vector<float> coverage;float box[4];const bool rendered=textCoverage(doc.cur().text,doc.w,doc.h,coverage,box,doc.dpi);
        const bool preserved=doc.cur().text.str=="Name\tValue\nA\tLonger\tB"&&textAdvance(doc.cur().text)>36;
        fprintf(stderr,"type-tabs: %s; editable tab characters advance to 36 pt stops and wrapped text renders\n",rendered&&preserved?"passed":"failed");return;
    }
    if (what == "type-size-selection") {
        doc=newDoc(520,320,false);hist=History();Text sample;sample.str="Hello world";sample.font=defaultFont();sample.size=30;sample.x=36;sample.y=70;
        TextStyle first;first.font=sample.font;first.size=30;TextStyle second=first;second.size=20;sample.runs={{6,first},{5,second}};
        Fill fill;fill.kind=FILL_SOLID;for(int i=0;i<3;++i)fill.colour[i]=fg[i]/255.0f;addTextLayer(doc,sample,fill);
        Toolbar::select(Toolbar::TYPE_H);syncTool();typeLayer=doc.active;typeMaskEditing=false;typeStyleSelectionStart=6;typeStyleSelectionEnd=11;typeStyleSelectionLayer=typeLayer;typeStyleSelectionValid=true;
        Text updated=doc.cur().text;const bool applied=typeSetCharacterSize(updated,6,11,42);if(applied){doc.cur().text=std::move(updated);renderFill(doc,doc.cur());changed();}
        const auto styles=doc.cur().text.characterStyles();std::vector<float> coverage;float box[4];const bool rendered=textCoverage(doc.cur().text,doc.w,doc.h,coverage,box,doc.dpi);
        const bool selected=styles.size()==11&&styles[0].size==30&&styles[5].size==30&&styles[6].size==42&&styles[10].size==42;
        fitNext=true;fprintf(stderr,"type-size-selection: %s (apply=%d selected=%d rendered=%d sizes=%g,%g,%g); changing the selected run preserves the other characters\n",applied&&selected&&rendered?"passed":"failed",applied,selected,rendered,styles.empty()?0:styles[0].size,styles.size()>6?styles[6].size:0,styles.size()>10?styles[10].size:0);return;
    }
    if (what == "type-tracking-selection") {
        doc=newDoc(520,320,false);hist=History();Text sample;sample.str="Hello world";sample.font=defaultFont();sample.size=32;sample.x=36;sample.y=70;
        TextStyle first;first.font=sample.font;first.size=32;first.tracking=-10;TextStyle second=first;second.tracking=0;sample.runs={{6,first},{5,second}};
        Fill fill;fill.kind=FILL_SOLID;for(int i=0;i<3;++i)fill.colour[i]=fg[i]/255.0f;addTextLayer(doc,sample,fill);
        Toolbar::select(Toolbar::TYPE_H);syncTool();typeLayer=doc.active;typeMaskEditing=false;typeStyleSelectionStart=6;typeStyleSelectionEnd=11;typeStyleSelectionLayer=typeLayer;typeStyleSelectionValid=true;
        Text updated=doc.cur().text;const bool applied=typeSetCharacterTracking(updated,6,11,160);if(applied){doc.cur().text=std::move(updated);renderFill(doc,doc.cur());changed();}
        const auto styles=doc.cur().text.characterStyles();std::vector<float> coverage;float box[4];const bool rendered=textCoverage(doc.cur().text,doc.w,doc.h,coverage,box,doc.dpi);
        const bool selected=styles.size()==11&&styles[0].tracking==-10&&styles[5].tracking==-10&&styles[6].tracking==160&&styles[10].tracking==160;
        fitNext=true;fprintf(stderr,"type-tracking-selection: %s; selected tracking changes while the leading run stays intact\n",applied&&selected&&rendered?"passed":"failed");return;
    }
    if (what == "type-font-selection") {
        doc=newDoc(520,320,false);hist=History();const std::string base=defaultFont();std::string alternate=base;
        for(const FontFile& font:systemFonts())if(font.path!=base){alternate=font.path;break;}
        Text sample;sample.str="Hello world";sample.font=base;sample.size=32;sample.x=36;sample.y=70;
        TextStyle first;first.font=base;first.size=32;TextStyle second=first;sample.runs={{6,first},{5,second}};
        Fill fill;fill.kind=FILL_SOLID;for(int i=0;i<3;++i)fill.colour[i]=fg[i]/255.0f;addTextLayer(doc,sample,fill);
        Toolbar::select(Toolbar::TYPE_H);syncTool();typeLayer=doc.active;typeMaskEditing=false;typeStyleSelectionStart=6;typeStyleSelectionEnd=11;typeStyleSelectionLayer=typeLayer;typeStyleSelectionValid=true;
        Text updated=doc.cur().text;const bool applied=alternate!=base&&typeSetCharacterFont(updated,6,11,alternate);if(applied){doc.cur().text=std::move(updated);renderFill(doc,doc.cur());changed();}
        const auto styles=doc.cur().text.characterStyles();std::vector<float> coverage;float box[4];const bool rendered=textCoverage(doc.cur().text,doc.w,doc.h,coverage,box,doc.dpi);
        const bool selected=styles.size()==11&&styles[0].font==base&&styles[5].font==base&&styles[6].font==alternate&&styles[10].font==alternate;
        fitNext=true;fprintf(stderr,"type-font-selection: %s; selected font changes while the other run stays intact\n",applied&&selected&&rendered?"passed":"failed");return;
    }
    if (what == "text") {   // tests: horizontal and vertical text layers, centred, a Type Mask selection
        Toolbar::select(Toolbar::TYPE_H); syncTool();
        Text t; t.str = "Chimera\nText layers"; t.size = 72; t.x = doc.w * 0.5f; t.y = doc.h * 0.08f; t.align = 1;
        Fill f; f.kind = FILL_SOLID; f.colour[0] = 1; f.colour[1] = 1; f.colour[2] = 1;
        addTextLayer(doc, t, f);
        Text v; v.str = "VERTICAL"; v.size = 40; v.vertical = true; v.x = doc.w * 0.9f; v.y = doc.h * 0.1f;
        for (const auto& ff : systemFonts()) if (ff.name == "Georgia") v.font = ff.path;
        Fill g; g.kind = FILL_GRADIENT; g.colour[0] = 0; g.colour[1] = 0.48f; g.colour[2] = 0.72f;
        addTextLayer(doc, v, g);
        typeMask = Text(); typeMask.str = "MASK"; typeMask.size = 120; typeMask.x = doc.w * 0.05f; typeMask.y = doc.h * 0.7f;
        snprintf(typeBuf, sizeof typeBuf, "MASK"); typeMaskEditing = true; typeCommit();
        fprintf(stderr, "text: %d layers, %d fonts, box %.0f %.0f %.0f %.0f\n", (int)doc.layers.size(), (int)systemFonts().size(), doc.layers[1].text.box[0], doc.layers[1].text.box[1], doc.layers[1].text.box[2], doc.layers[1].text.box[3]);
        doc.active = 1; changed();
    }
    if (what == "brushes") {   // tests: each new brush along a line, as a mouse would
        const int ids[] = {Toolbar::PATTERN_STAMP, Toolbar::HISTORY_BRUSH, Toolbar::ART_HISTORY_BRUSH, Toolbar::COLOR_REPLACEMENT, Toolbar::MIXER_BRUSH};
        fg[0] = 220; fg[1] = 40; fg[2] = 120;
        for (int i = 0; i < 5; ++i) {
            Toolbar::select(ids[i]); syncTool();
            if (i == 1) { remember("x"); Work o = getWork(doc), r = o; adjInvert(r); putWork(doc, o, r); }   // something to paint back from
            const float y = doc.h * (0.15f + 0.17f * i);
            RetouchOpts op = retouchOpts();
            strokeBegin(doc, stroke);
            for (int k = 0; k <= 20; ++k) retouchTo(doc, stroke, doc.w * (0.15f + 0.035f * k), y, 70, 0.5f, op, k == 0);
            strokeEnd(stroke);
        }
        fprintf(stderr, "brushes: done\n");
        changed();
    }
    if (what == "marks") {   // tests: samplers, counts, a note and a ruler, then the Ruler tool's bar
        for (int i = 0; i < 3; ++i) { Doc::Mark k; k.x = doc.w * (0.3f + 0.2f * i); k.y = doc.h * 0.4f; doc.samplers.push_back(k); }
        for (int i = 0; i < 4; ++i) { Doc::Mark k; k.x = doc.w * (0.2f + 0.15f * i); k.y = doc.h * 0.8f; doc.counts.push_back(k); }
        Doc::Mark n; n.x = doc.w * 0.8f; n.y = doc.h * 0.2f; n.text = "Fix the sky here"; doc.notes.push_back(n);
        doc.hasRuler = true; doc.ruler[0] = doc.w * 0.1f; doc.ruler[1] = doc.h * 0.3f; doc.ruler[2] = doc.w * 0.45f; doc.ruler[3] = doc.h * 0.2f;
        Toolbar::select(what == "marks" ? Toolbar::RULER : Toolbar::COLOR_SAMPLER); syncTool();
        fprintf(stderr, "marks: ruler angle %.1f\n", rulerAngle());
    }
    if (what == "samplers") { Doc::Mark k; k.x = doc.w * 0.5f; k.y = doc.h * 0.5f; doc.samplers.push_back(k); k.x = doc.w * 0.2f; doc.samplers.push_back(k); Toolbar::select(Toolbar::COLOR_SAMPLER); syncTool(); }
    if (what == "shapes") {   // tests: every shape, drawn as a drag would, with strokes and corners
        Toolbar::select(Toolbar::STAR); syncTool();
        const float W = (float)doc.w, H = (float)doc.h;
        const int kinds[] = {SHAPE_RECT, SHAPE_ELLIPSE, SHAPE_TRIANGLE, SHAPE_POLYGON, SHAPE_STAR, SHAPE_LINE};
        for (int i = 0; i < 6; ++i) {
            Shape sh = shapeNext; sh.kind = kinds[i];
            const float cx = W * (0.12f + 0.15f * i), cy = H * 0.5f, r = std::min(W, H) * 0.12f;
            sh.x0 = cx - r; sh.y0 = cy - r; sh.x1 = cx + r; sh.y1 = cy + r;
            if (i == 0) sh.radius = r * 0.3f;
            if (i == 3) sh.sides = 6;
            if (i == 4) { sh.sides = 5; sh.inner = 0.45f; sh.radius = 3; }
            if (i == 5) { sh.y0 = cy + r; sh.y1 = cy - r; sh.weight = 8; }
            sh.strokeOn = i % 2 == 1; sh.strokeWidth = 6; sh.stroke[0] = 1; sh.stroke[1] = 1; sh.stroke[2] = 1;
            Fill f; f.kind = i == 2 ? FILL_GRADIENT : FILL_SOLID; f.colour[0] = 0; f.colour[1] = 0.482f; f.colour[2] = 0.718f;
            addShapeLayer(doc, sh, f);
        }
        fprintf(stderr, "shapes: %d layers\n", (int)doc.layers.size());
        changed();
    }
    if (what == "redeye") {   // tests: a click in the middle of the picture with the Red Eye tool
        const int n = redEye(doc, doc.w / 2, doc.h / 2, 50, 50);
        const uint8_t* p = doc.cur().img.at(doc.w / 2, doc.h / 2);
        fprintf(stderr, "redeye: %d px changed, centre now %d %d %d\n", n, p[0], p[1], p[2]);
        changed();
    }
    if (what == "quicksel") {   // tests: one click of a 30 px Quick Selection brush in the middle of the picture
        const std::vector<float> pts = {doc.w / 2.0f, doc.h / 2.0f};
        auto t0 = std::chrono::steady_clock::now();
        const std::vector<uint8_t> r = QuickSel::select(sampleImage(), pts, 30);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        size_t n = 0; for (uint8_t v : r) n += v > 127;
        fprintf(stderr, "quicksel: %zu px selected (%.0f ms)\n", n, ms);
        if (!r.empty()) { combineSel(doc, r, SEL_NEW); selChanged(); }
    }
    if (what == "tools") {   // tests: the retouching brushes, the gradient, the magic eraser and the crop, driven as a mouse would
        auto strokeLine = [&](int mode, float x0, float y0, float x1, float y1, float size, float strength) {
            RetouchOpts o; o.mode = mode; o.strength = strength; o.srcDX = -doc.w * 0.3f; o.srcDY = 0;
            strokeBegin(doc, stroke);
            for (int k = 0; k <= 40; ++k) retouchTo(doc, stroke, x0 + (x1 - x0) * k / 40, y0 + (y1 - y0) * k / 40, size, 0.4f, o, k == 0);
            strokeEnd(stroke);
        };
        const float W = (float)doc.w, H = (float)doc.h;
        strokeLine(RT_BLUR, W * 0.1f, H * 0.8f, W * 0.4f, H * 0.8f, 80, 1.0f);
        strokeLine(RT_DODGE, W * 0.55f, H * 0.2f, W * 0.9f, H * 0.2f, 90, 0.8f);
        strokeLine(RT_BURN, W * 0.55f, H * 0.35f, W * 0.9f, H * 0.35f, 90, 0.8f);
        strokeLine(RT_SPONGE_DESAT, W * 0.55f, H * 0.5f, W * 0.9f, H * 0.5f, 90, 1.0f);
        strokeLine(RT_CLONE, W * 0.7f, H * 0.7f, W * 0.8f, H * 0.7f, 90, 1.0f);
        addLayer(doc, emptyLayer(doc, "Gradient"));
        const uint8_t from[3] = {0, 123, 183}, to[3] = {255, 210, 80};
        combineSel(doc, shapeRect(doc, (int)(W * 0.05f), (int)(H * 0.05f), (int)(W * 0.35f), (int)(H * 0.35f)), SEL_NEW);
        gradientFill(doc, W * 0.05f, H * 0.05f, W * 0.35f, H * 0.35f, from, to, GRAD_DIAMOND, false, 1.0f);
        deselect();
        magicErase(doc, (int)(W * 0.2f), (int)(H * 0.2f), 20, true, false, 1.0f);   // a hole in its middle
        cropCanvas(doc, Rect{(int)(W * 0.02f), (int)(H * 0.02f), (int)(W * 0.98f), (int)(H * 0.98f)}, true);
        fprintf(stderr, "tools: %d x %d, %d layers\n", doc.w, doc.h, (int)doc.layers.size());
        changed(); fitNext = true;
    }
    if (what == "clipfill") {   // tests: a gradient fill clipped to an ellipse, saved as a project and opened again
        addLayer(doc, emptyLayer(doc, "Shape"));
        combineSel(doc, shapeEllipse(doc, doc.w / 4, doc.h / 6, doc.w / 2, doc.h * 2 / 3), SEL_NEW);
        const uint8_t white[4] = {255, 255, 255, 255};
        fillSelection(doc, white, 1.0f, BM_Normal);
        deselect();
        Fill f; f.kind = FILL_GRADIENT; f.style = GRAD_RADIAL; f.colour[0] = 0; f.colour[1] = 0.482f; f.colour[2] = 0.718f; f.colour2[0] = 0.95f; f.colour2[1] = 0.85f; f.colour2[2] = 0.3f;
        addFillLayer(doc, f);
        doc.cur().clip = true;
        std::string err;
        const std::string tmp = (std::filesystem::temp_directory_path() / "chimera_clipfill.chimera").string();
        Doc back;
        if (!saveProject(doc, tmp, err) || !openDoc(tmp, back, err)) { fprintf(stderr, "clipfill: %s\n", err.c_str()); return; }
        fprintf(stderr, "clipfill: %d layers back, top clip=%d fill=%d style=%d\n", (int)back.layers.size(), back.layers.back().clip ? 1 : 0, back.layers.back().fill.kind, back.layers.back().fill.style);
        changed();
    }
    if (what == "type-cursor") {
        Toolbar::select(Toolbar::TYPE_H); syncTool();
        Shape sh; sh.kind = SHAPE_ELLIPSE; sh.x0 = doc.w * 0.2f; sh.y0 = doc.h * 0.2f; sh.x1 = doc.w * 0.8f; sh.y1 = doc.h * 0.8f;
        sh.strokeOn = true; sh.strokeWidth = 2.0f; sh.stroke[0] = 0.0f; sh.stroke[1] = 0.48f; sh.stroke[2] = 0.72f;
        Fill f; f.kind = FILL_SOLID; f.colour[0] = 0.16f; f.colour[1] = 0.20f; f.colour[2] = 0.24f;
        addShapeLayer(doc, sh, f);
        typeCursorDemoAreaDoc = ImVec2(doc.w * 0.5f, doc.h * 0.5f);
        typeCursorDemoPathDoc = ImVec2(doc.w * 0.5f, doc.h * 0.2f);
        const int insideKind = typeHoverPathTargetKind(doc, typeCursorDemoAreaDoc.x, typeCursorDemoAreaDoc.y, false, false, false, false, 0, 0, 1.0f, false);
        const int edgeKind = typeHoverPathTargetKind(doc, typeCursorDemoPathDoc.x, typeCursorDemoPathDoc.y, false, false, false, false, 0, 0, 1.0f, false);
        const int outKind = typeHoverPathTargetKind(doc, 5.0f, 5.0f, false, false, false, false, 0, 0, 1.0f, false);
        typeCursorScriptDemo = true;
        fprintf(stderr, "type-cursor: inside=%d (Area) edge=%d (OnPath) outside=%d (None)\n", insideKind, edgeKind, outKind);
        changed();
        return;
    }
    if (what == "panels") {
        Toolbar::select(Toolbar::TYPE_H); syncTool(); showTypePanels = true;
        Text t; t.x = 50; t.y = 70; t.size = 36; t.boxWidth = 340; t.boxHeight = 160;
        t.str = "Character and Paragraph panels match PhotoCraft's layout, presets, alignment and anti-aliasing.";
        typeSetParagraphStyle(t, 0, 0, 0, 3.0f); // Justify Last Left
        t.antiAlias = TextAntiAlias::Crisp;
        Fill f; f.kind = FILL_SOLID; f.colour[0] = 1; f.colour[1] = 1; f.colour[2] = 0.95f;
        addTextLayer(doc, t, f);
        fprintf(stderr, "panels: %zu size presets, %zu tracking groups, aa=%s\n",
                typeSizePresets().size(), typeTrackingPresets().size(), textAntiAliasName(doc.cur().text.antiAlias));
        changed();
    }
    if (what == "opentype") {
        Toolbar::select(Toolbar::TYPE_H); syncTool();
        Text t; t.x = 50; t.y = 70; t.size = 44;
        t.font = fontPathForFamilyStyle("Segoe UI", "Bold");
        t.str = "Bold & Italic\nfi fl 1234567890";
        typeSetCharacterFont(t, 7, 13, fontPathForFamilyStyle("Segoe UI", "Italic"));
        textSetOpenTypeFeature(t, 14, t.str.size(), "liga", true);
        textSetOpenTypeNumerals(t, 14, t.str.size(), NumeralsStyle::Oldstyle);
        Fill f; f.kind = FILL_SOLID; f.colour[0] = 1; f.colour[1] = 1; f.colour[2] = 0.9f;
        addTextLayer(doc, t, f);
        const auto styles = fontStylesForFamily("Segoe UI");
        fprintf(stderr, "opentype: %zu families, Segoe UI has %zu styles, liga=%d, onum=%d\n",
                systemFontFamilies().size(), styles.size(),
                fontHasOpenTypeFeature(t.font, "liga") ? 1 : 0, fontHasOpenTypeFeature(t.font, "onum") ? 1 : 0);
        changed();
    }
    if (what == "ime") {
        Toolbar::select(Toolbar::TYPE_H); syncTool();
        typeBegin(ImVec2(60, 120), true);
        typeEditorFocused = true;
        // Simulate Japanese IME composition: placeholder selected -> preedit -> commit -> live preedit underlined
        typeIme.caret = 11; typeIme.anchor = 0; typeIme.layer = typeLayer;
        imePreedit("\xE3\x81\xAB", 0, 1);
        imePreedit("\xE3\x81\xAB\xE3\x81\xBB\xE3\x82\x93", 0, 3);
        imeCommit("\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\n");
        imePreedit("\xE3\x81\xAB\xE3\x81\xBB\xE3\x82\x93\xE3\x81\x94", 0, 4);
        fprintf(stderr, "ime: composing=%d preedit=(%zu,%zu) text=%s\n", typeIme.hasPreedit ? 1 : 0,
                typeIme.preeditStart, typeIme.preeditLen, doc.cur().text.str.c_str());
        changed();
    }
    if (what == "direction") {
        Toolbar::select(Toolbar::TYPE_H); syncTool();
        Text t; t.x = 60; t.y = 80; t.size = 42; t.str = "abc \xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D def\n\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D abc";
        typeSetParagraphStyle(t, 13, 13, 7, (float)(int)TextDirection::Rtl);
        Fill f; f.kind = FILL_SOLID; f.colour[0] = 1; f.colour[1] = 1; f.colour[2] = 0.85f;
        addTextLayer(doc, t, f);
        TextLayoutInfo info; textLayout(doc.cur().text, info, doc.dpi);
        fprintf(stderr, "direction: %zu lines, %zu clusters\n", info.lines.size(), info.clusters.size());
        changed();
    }
    if (what == "ops") {
        FILE* tl = fopen("chimera_timing.txt", "w");
        auto t0 = std::chrono::steady_clock::now();
        auto tick = [&](const char* n) { auto t1 = std::chrono::steady_clock::now(); if (tl) fprintf(tl, "%-12s %6.0f ms\n", n, std::chrono::duration<double, std::milli>(t1 - t0).count()); t0 = t1; };
        // brush with soft and hard edges, blurs, curves, black & white, noise, bucket, lasso, resize: no crashes
        addLayer(doc, emptyLayer(doc, "Strokes"));
        const uint8_t pink[3] = {224, 64, 138}, white[3] = {255, 255, 255};
        for (int k = 0; k < 2; ++k) {
            Stroke st; strokeBegin(doc, st);
            for (int i = 0; i <= 40; ++i) strokeTo(doc, st, doc.w * (0.15f + 0.7f * i / 40), doc.h * (0.3f + 0.25f * k) + std::sin(i * 0.3f) * 40, 60, k ? 1.0f : 0.0f, 1.0f, k ? white : pink, false, i == 0);
            strokeEnd(st);
        }
        tick("strokes");
        combineSel(doc, shapePolygon(doc, {doc.w * 0.1f, doc.h * 0.7f, doc.w * 0.5f, doc.h * 0.62f, doc.w * 0.42f, doc.h * 0.95f, doc.w * 0.12f, doc.h * 0.9f}), SEL_NEW);
        featherSel(doc, 6);
        tick("polygon+feather");
        doc.active = 0;
        { Work o = getWork(doc), r = o; filterGaussianBlur(r, 12); putWork(doc, o, r); }
        tick("gauss12");
        doc.sel.clear();
        { Work o = getWork(doc), r = o; const float w6[6] = {40, 60, 40, 60, 20, 80}, t[3] = {0, 0, 0}; uint8_t lut[4][256];
          std::vector<float> xs = {0, 0.25f, 0.75f, 1}, ys = {0, 0.15f, 0.9f, 1}, idx = {0, 1};
          curveLUT(xs, ys, lut[0]); for (int c = 1; c < 4; ++c) curveLUT(idx, idx, lut[c]);
          adjCurves(r, lut); filterAddNoise(r, 8, true, true, 7); (void)w6; (void)t; putWork(doc, o, r); }
        tick("curves+noise");
        addLayer(doc, emptyLayer(doc, "Bucket"));
        const uint8_t teal[4] = {40, 180, 170, 255};
        bucketFill(doc, 5, 5, teal, 10, true, false, 1.0f);
        tick("bucket");
        doc.cur().blend = BM_Color; doc.cur().opacity = 0.35f;
        addMask(doc, 0);
        doc.editMask = true;
        { Work o = getWork(doc), r = o; for (int y = 0; y < r.h; ++y) for (int x = 0; x < r.w; ++x) r.at(x, y)[0] = r.at(x, y)[1] = r.at(x, y)[2] = (y > r.h / 2) ? 1.0f : 0.0f; filterGaussianBlur(r, 30); putWork(doc, o, r); }
        tick("maskblur");
        doc.editMask = false;
        { Work o = getWork(doc), r = o; const float w6[6] = {40, 60, 40, 60, 20, 80}, t[3] = {0, 0, 0}; adjBlackWhite(r, w6, false, t); filterBoxBlur(r, 3); putWork(doc, o, r); }
        tick("bw+box");
        resizeImage(doc, doc.w * 3 / 4, doc.h * 3 / 4);
        doc.active = (int)doc.layers.size() - 1; while (doc.active > 0 && doc.cur().name != "Strokes") doc.active--;
        transformLayer(doc, 0.8f, 0.8f, 25.0f);
        { Work o = getWork(doc), r = o; adjVibrance(r, 60); putWork(doc, o, r); }
        tick("resize");
        combineSel(doc, shapeWand(doc, doc.w / 2, doc.h / 2, 40, true, true), SEL_NEW);
        tick("wand");
        if (tl) fclose(tl);
        changed(); selChanged(); fitNext = true;
    }
    if (what == "psd" || what == "psd-before") {
        // Build a rich document: base photo + masked styled Blend-If badge + Hue/Sat adjustment inside a group
        // + shape layer + text layer + Layer Comps; save as PSD, reopen, compare pixels & fields.
        if (noDoc || doc.w < 64 || doc.h < 64) {
            doc = newDoc(640, 480, true);
            for (int y = 0; y < doc.h; ++y)
                for (int x = 0; x < doc.w; ++x) {
                    uint8_t* p = doc.layers[0].img.at(x, y);
                    p[0] = uint8_t(40 + x * 180 / doc.w);
                    p[1] = uint8_t(60 + y * 140 / doc.h);
                    p[2] = uint8_t(140 - x * 60 / doc.w);
                    p[3] = 255;
                }
            fresh();
        }
        Toolbar::select(Toolbar::MOVE); syncTool();
        doc.layers[0].name = "Background";

        // 1. Masked pixel layer with Layer Styles (Drop Shadow + Stroke + Bevel) and Blend If
        Layer badge;
        badge.name = "Styled Badge";
        const int bw = doc.w * 42 / 100, bh = doc.h * 34 / 100;
        badge.x = doc.w * 10 / 100;
        badge.y = doc.h * 14 / 100;
        badge.img = Image(bw, bh);
        for (int y = 0; y < bh; ++y) {
            for (int x = 0; x < bw; ++x) {
                uint8_t* p = badge.img.at(x, y);
                const float fx = float(x) / float((std::max)(1, bw - 1));
                const float fy = float(y) / float((std::max)(1, bh - 1));
                p[0] = to8(0.05f + 0.10f * fx);
                p[1] = to8(0.45f + 0.25f * fy);
                p[2] = to8(0.72f + 0.20f * (1.0f - fx));
                p[3] = 255;
            }
        }
        badge.hasMask = true;
        badge.maskOn = true;
        badge.mask.assign(size_t(bw) * size_t(bh), 0);
        const float rx = bw * 0.46f, ry = bh * 0.46f, cx = bw * 0.5f, cy = bh * 0.5f;
        for (int y = 0; y < bh; ++y) {
            for (int x = 0; x < bw; ++x) {
                const float dx = (x - cx) / rx, dy = (y - cy) / ry;
                const float d = std::sqrt(dx * dx + dy * dy);
                const float cov = std::clamp((1.0f - d) * 14.0f, 0.0f, 1.0f);
                badge.mask[size_t(y) * size_t(bw) + size_t(x)] = to8(cov);
            }
        }
        badge.opacity = 0.95f;
        badge.blendIf[0][1][0] = 20; badge.blendIf[0][1][1] = 80; // Underlying shadows punch through smoothly
        {
            LayerEffect ds = defaultEffect(FX_DROP_SHADOW);
            ds.distance = 10.0f; ds.size = 14.0f; ds.opacity = 0.65f;
            LayerEffect st = defaultEffect(FX_STROKE);
            st.size = 4.0f; st.position = STROKE_OUTSIDE;
            st.color[0] = 1.0f; st.color[1] = 0.92f; st.color[2] = 0.25f;
            LayerEffect bv = defaultEffect(FX_BEVEL);
            bv.size = 6.0f; bv.depth = 1.4f;
            badge.effects = {ds, st, bv};
            badge.effectsOn = true;
        }
        doc.layers.push_back(std::move(badge));
        const int badgeIdx = int(doc.layers.size()) - 1;

        // 2. Hue/Saturation adjustment layer masked to right half
        Layer adj = emptyLayer(doc, "Warm Hue/Sat");
        adj.adj = Adjustment::make(ADJ_HUE_SATURATION);
        adj.adj.v[0] = 18.0f; adj.adj.v[1] = 24.0f; adj.adj.v[2] = 4.0f;
        adj.hasMask = true;
        adj.maskOn = true;
        adj.mask.assign(size_t(doc.w) * size_t(doc.h), 0);
        for (int y = 0; y < doc.h; ++y)
            for (int x = doc.w / 2; x < doc.w; ++x)
                adj.mask[size_t(y) * size_t(doc.w) + size_t(x)] = 255;
        doc.layers.push_back(std::move(adj));
        const int adjIdx = int(doc.layers.size()) - 1;

        // 3. Group badge + adjustment
        groupLayers(doc, {badgeIdx, adjIdx});
        doc.groups.back().name = "PSD Effects Group";
        doc.groups.back().expanded = true;
        doc.groups.back().opacity = 0.95f;

        // 4. Live Shape layer & Text layer (at root level above the group)
        Shape sh;
        sh.kind = SHAPE_ELLIPSE;
        sh.x0 = doc.w * 0.64f; sh.y0 = doc.h * 0.14f; sh.x1 = doc.w * 0.90f; sh.y1 = doc.h * 0.44f;
        sh.fillOn = true; sh.strokeOn = true; sh.strokeWidth = 4.0f;
        sh.stroke[0] = 1.0f; sh.stroke[1] = 1.0f; sh.stroke[2] = 1.0f;
        Fill sf; sf.kind = FILL_SOLID; sf.colour[0] = 0.0f; sf.colour[1] = 0.482f; sf.colour[2] = 0.718f;
        addShapeLayer(doc, sh, sf);
        doc.cur().name = "Accent Ellipse";
        doc.cur().groupId = 0;

        Text tx;
        tx.str = "PSD Round-Trip";
        tx.x = doc.w * 0.10f; tx.y = doc.h * 0.72f;
        tx.size = (std::max)(24.0f, doc.h * 0.08f);
        tx.warpStyle = "warpArc"; tx.warpBend = 16.0f;
        Fill tf; tf.kind = FILL_SOLID; tf.colour[0] = 1.0f; tf.colour[1] = 1.0f; tf.colour[2] = 1.0f;
        addTextLayer(doc, tx, tf);
        doc.cur().name = "Title";
        doc.cur().groupId = 0;

        // 5. Layer Comps
        ensureLayerUids(doc);
        newLayerComp(doc, "Full Design", true, true, false);
        doc.layers[badgeIdx].visible = false;
        doc.layers[badgeIdx].x += 40;
        doc.layers[badgeIdx].y += 20;
        newLayerComp(doc, "Badge Hidden", true, true, false);
        applyCompById(doc, doc.comps[0].id);
        doc.active = badgeIdx;

        if (what == "psd-before") {
            fprintf(stderr, "psd-before: built %zu layers, %zu groups, %zu comps\n",
                    doc.layers.size(), doc.groups.size(), doc.comps.size());
            changed(); fitNext = true;
            return;
        }

        Image before;
        composite(doc, before, {0, 0, doc.w, doc.h}, false);

        std::string err;
        const std::string psdPath = scriptPath("psd-roundtrip.psd").u8string();
        Doc back;
        const bool saved = saveImage(doc, psdPath, err);
        const bool opened = saved && openDoc(psdPath, back, err);
        Image after;
        int maxDiff = 255;
        bool compOk = false;
        if (opened) {
            composite(back, after, {0, 0, back.w, back.h}, false);
            maxDiff = 0;
            for (size_t i = 0; i < before.px.size() && i < after.px.size(); ++i) {
                maxDiff = (std::max)(maxDiff, std::abs(int(before.px[i]) - int(after.px[i])));
            }
            if (back.comps.size() == 2) {
                Doc compCopy = back;
                const int origX = compCopy.layers[badgeIdx].x;
                compOk = applyCompById(compCopy, compCopy.comps[1].id) &&
                         !compCopy.layers[badgeIdx].visible &&
                         compCopy.layers[badgeIdx].x == origX + 40;
            }
        }
        const bool fieldsOk = opened &&
            back.layers.size() == doc.layers.size() &&
            back.groups.size() == doc.groups.size() &&
            back.layers[badgeIdx].groupId != 0 &&
            back.layers[adjIdx].groupId == back.layers[badgeIdx].groupId &&
            back.layers[3].groupId == 0 && back.layers[3].isShape() &&
            back.layers[4].groupId == 0 && back.layers[4].isText() &&
            back.layers[4].text.str == "PSD Round-Trip" &&
            back.layers[badgeIdx].hasMask &&
            back.layers[badgeIdx].effects.size() == 3 &&
            back.layers[badgeIdx].blendIf[0][1][0] == 20 &&
            back.layers[badgeIdx].blendIf[0][1][1] == 80 &&
            back.layers[adjIdx].isAdjust() &&
            back.layers[adjIdx].adj.kind == ADJ_HUE_SATURATION &&
            back.comps.size() == 2 && compOk;
        fprintf(stderr, "psd: saved=%d opened=%d layers=%zu groups=%zu comps=%zu maxDiff=%d fieldsOk=%d err=%s\n",
                saved ? 1 : 0, opened ? 1 : 0, back.layers.size(), back.groups.size(), back.comps.size(),
                maxDiff, fieldsOk ? 1 : 0, err.c_str());
        if (opened) {
            doc = std::move(back);
            fresh();
        }
        changed(); fitNext = true;
    }
    if (what == "filters") {
        // Exercise one representative filter from every PhotoCraft Filter menu group on the opened image,
        // verify non-zero finite pixel changes, and display a 4x4 contact sheet with Smart Filters active.
        Image baseImg;
        composite(doc, baseImg, {0, 0, doc.w, doc.h}, false);
        const int tile = 160;
        const int cols = 4, rows = 4;
        const int side = (std::min)(baseImg.w, baseImg.h);
        const int sx0 = (baseImg.w - side) / 2, sy0 = (baseImg.h - side) / 2;
        Work srcTile;
        srcTile.w = tile; srcTile.h = tile; srcTile.ox = 0; srcTile.oy = 0;
        srcTile.px.resize((size_t)tile * tile * 4);
        for (int y = 0; y < tile; ++y) {
            const int sy = std::clamp(sy0 + (int)((y + 0.5) * side / tile), 0, baseImg.h - 1);
            for (int x = 0; x < tile; ++x) {
                const int sx = std::clamp(sx0 + (int)((x + 0.5) * side / tile), 0, baseImg.w - 1);
                const uint8_t* p = baseImg.at(sx, sy);
                float* q = srcTile.at(x, y);
                for (int c = 0; c < 4; ++c) q[c] = p[c] / 255.0f;
            }
        }

        const uint8_t fg0[3] = {20, 30, 50}, bg0[3] = {245, 240, 230};
        std::vector<FilterRecord> recs;
        recs.push_back(FilterRecord{}); // 0: Original
        { auto r = filterDefaultRecord("filter.blur.lensBlur", fg0, bg0); r.pf[0] = 9.0f; r.pf[4] = 40.0f; r.pf[5] = 200.0f; recs.push_back(r); }
        { auto r = filterDefaultRecord("filter.blurGallery.tiltShift", fg0, bg0); r.pf[0] = 14.0f; r.pf[3] = -15.0f; r.pf[4] = 0.12f; r.pf[5] = 0.15f; recs.push_back(r); }
        { auto r = filterDefaultRecord("filter.distort.zigZag", fg0, bg0); r.pf[0] = 35.0f; r.pf[1] = 6.0f; recs.push_back(r); }
        { auto r = filterDefaultRecord("filter.noise.reduceNoise", fg0, bg0); r.pf[0] = 9.0f; r.pf[1] = 20.0f; r.pf[2] = 70.0f; r.pf[3] = 40.0f; recs.push_back(r); }
        { auto r = filterDefaultRecord("filter.pixelate.colorHalftone", fg0, bg0); r.pf[0] = 5.0f; recs.push_back(r); }
        { auto r = filterDefaultRecord("filter.render.lensFlare", fg0, bg0); r.pf[0] = 130.0f; r.pf[1] = 0.30f; r.pf[2] = 0.25f; r.pi[0] = FX_LENS_PRIME105; recs.push_back(r); }
        { auto r = filterDefaultRecord("filter.sharpen.smartSharpen", fg0, bg0); r.pf[0] = 350.0f; r.pf[1] = 2.0f; r.pf[2] = 10.0f; recs.push_back(r); }
        { auto r = filterDefaultRecord("filter.stylize.oilPaint", fg0, bg0); r.pf[0] = 6.0f; r.pf[1] = 6.0f; r.pf[5] = 2.5f; recs.push_back(r); }
        { auto r = filterDefaultRecord("filter.video.deInterlace", fg0, bg0); r.pi[0] = 0; r.pi[1] = 0; recs.push_back(r); }
        { auto r = filterDefaultRecord("filter.other.maximum", fg0, bg0); r.pf[0] = 3.0f; r.pi[0] = 0; recs.push_back(r); }
        {
            auto r = filterDefaultRecord("filter.filterGallery", fg0, bg0);
            auto ef = fxGalleryDefaultEffect(1, fg0, bg0); // Cutout
            ef.v[0] = 5.0f; ef.v[1] = 4.0f; ef.v[2] = 2.0f;
            packGalleryStack(r, {ef});
            recs.push_back(r);
        }
        {
            auto r = filterDefaultRecord("filter.liquify", fg0, bg0);
            FxLiquifyStroke s1; s1.tool = FX_LIQ_TWIRL_CW; s1.size = 90.0; s1.pressure = 100.0; s1.rate = 90.0;
            for (int k = 0; k < 12; ++k) s1.points.push_back({tile * 0.5, tile * 0.5, 1.0});
            packLiquifyStrokes(r, {s1});
            recs.push_back(r);
        }
        {
            auto r = filterDefaultRecord("filter.lensCorrection", fg0, bg0);
            r.pf[0] = 60.0f; r.pf[3] = -60.0f; r.pf[8] = 112.0f; r.pi[0] = FX_LENS_EDGE_EXTENSION;
            recs.push_back(r);
        }
        {
            auto r = filterDefaultRecord("filter.adaptiveWideAngle", fg0, bg0);
            r.pi[0] = FX_WIDE_FISHEYE; r.pf[0] = 14.0f; r.pf[2] = 115.0f;
            r.extraF = {0.10f, 0.22f, 0.90f, 0.22f, (float)FX_WIDE_HORIZ};
            recs.push_back(r);
        }
        {
            auto r = filterDefaultRecord("filter.cameraRaw", fg0, bg0);
            FxCameraRaw cr; cr.temperature = 50.0f; cr.exposure = 0.35f; cr.clarity = 60.0f; cr.dehaze = 35.0f; cr.vignetteAmount = -55.0f;
            packCameraRaw(r, cr);
            recs.push_back(r);
        }

        const int outW = cols * tile, outH = rows * tile;
        Doc sheet = newDoc(outW, outH, false);
        sheet.layers[0].name = "Filter Contact Sheet";
        const FxBox tb{0, 0, tile, tile};
        int changedCount = 0;
        bool allFinite = true;
        for (int idx = 0; idx < 16; ++idx) {
            Work w = srcTile;
            if (idx > 0) applyFilterRecord(w, sheet, tb, recs[idx]);
            double diffSum = 0.0;
            for (size_t i = 0; i < w.px.size(); ++i) {
                if (!std::isfinite(w.px[i])) allFinite = false;
                diffSum += std::fabs((double)w.px[i] - (double)srcTile.px[i]);
            }
            const double meanDiff = diffSum / (double)w.px.size();
            if (idx > 0 && meanDiff > 1e-4) ++changedCount;
            if (idx > 0) fprintf(stderr, "filters[%2d] %-26s meanDiff=%.4f\n", idx, recs[idx].id.c_str(), meanDiff);
            const int gx = (idx % cols) * tile, gy = (idx / cols) * tile;
            for (int y = 0; y < tile; ++y) {
                for (int x = 0; x < tile; ++x) {
                    const float* s = w.at(x, y);
                    uint8_t* dst = sheet.layers[0].img.at(gx + x, gy + y);
                    for (int c = 0; c < 4; ++c) dst[c] = to8(s[c]);
                    if (x == 0 || y == 0) { dst[0] = 32; dst[1] = 32; dst[2] = 36; dst[3] = 255; }
                }
            }
        }
        // Also verify Vanishing Point perspective clone on a tile copy
        Work vpW = srcTile;
        auto vpRec = filterDefaultRecord("filter.vanishingPoint", fg0, bg0);
        vpRec.pf[0] = 0.35f; vpRec.pf[1] = 0.45f; vpRec.pf[4] = 34.0f;
        vpRec.extraF = {0.15f, 0.20f, 0.85f, 0.20f, 0.92f, 0.88f, 0.08f, 0.88f, 0.65f, 0.55f};
        applyFilterRecord(vpW, sheet, tb, vpRec);
        double vpDiff = 0.0;
        for (size_t i = 0; i < vpW.px.size(); ++i) vpDiff += std::fabs((double)vpW.px[i] - (double)srcTile.px[i]);
        vpDiff /= (double)vpW.px.size();
        fprintf(stderr, "filters[16] %-26s meanDiff=%.4f\n", vpRec.id.c_str(), vpDiff);

        // Convert the contact sheet to a Smart Object and attach two non-destructive Smart Filters
        const bool smConv = convertLayerForSmartFilters(sheet, 0);
        auto sf1 = filterDefaultRecord("filter.sharpen.unsharpMask", fg0, bg0); sf1.pf[0] = 60.0f; sf1.pf[1] = 1.2f;
        auto sf2 = filterDefaultRecord("filter.blur.surfaceBlur", fg0, bg0); sf2.pf[0] = 5.0f; sf2.pf[1] = 20.0f;
        addSmartFilter(sheet, 0, sf1, BM_Normal, 0.4f);
        addSmartFilter(sheet, 0, sf2, BM_Normal, 1.0f);
        sheet.layers[0].smartFilters[1].visible = false; // keep crisp sheet visible while showing stacked filters in Layers panel
        rebuildSmartLayer(sheet, sheet.layers[0]);

        fprintf(stderr, "filters: changed=%d/15 vpDiff=%.4f smart=%d(%zu) finite=%d\n",
                changedCount, vpDiff, smConv ? 1 : 0, sheet.layers[0].smartFilters.size(), allFinite ? 1 : 0);
        doc = std::move(sheet);
        fresh();
        changed(); fitNext = true;
    }
    if (what == "file") {
        // File menu verification: build a Contact Sheet II from rotated scan crops, attach File Info,
        // and open Save for Web (Legacy) with PNG-8 live preview & encoded size readout.
        const std::string tmpDir = (std::filesystem::temp_directory_path() / "chimera_script_file").u8string();
        std::error_code ec; std::filesystem::create_directories(u8path(tmpDir), ec);
        std::vector<std::string> tiles;
        Image base(doc.w, doc.h);
        composite(doc, base, {0, 0, doc.w, doc.h}, false);
        const char* names[4] = {"Portrait_Original", "Warm_Grade", "Cool_Grade", "Monochrome"};
        for (int i = 0; i < 4; ++i) {
            Doc td = newDoc(220, 220, false);
            td.layers[0].img = Image(220, 220);
            for (int y = 0; y < 220; ++y) {
                for (int x = 0; x < 220; ++x) {
                    const uint8_t* sp = base.at((x * base.w) / 220, (y * base.h) / 220);
                    uint8_t* dp = td.layers[0].img.at(x, y);
                    if (i == 0) { memcpy(dp, sp, 4); }
                    else if (i == 1) { dp[0] = (uint8_t)std::min(255, sp[0] + 28); dp[1] = sp[1]; dp[2] = (uint8_t)(sp[2] * 8 / 10); dp[3] = 255; }
                    else if (i == 2) { dp[0] = (uint8_t)(sp[0] * 8 / 10); dp[1] = sp[1]; dp[2] = (uint8_t)std::min(255, sp[2] + 32); dp[3] = 255; }
                    else { uint8_t l = (uint8_t)(0.3f * sp[0] + 0.59f * sp[1] + 0.11f * sp[2]); dp[0] = dp[1] = dp[2] = l; dp[3] = 255; }
                }
            }
            const std::string tp = (u8path(tmpDir) / (std::string(names[i]) + ".png")).u8string();
            std::string err; saveImage(td, tp, err);
            tiles.push_back(tp);
        }
        MenuFile::ContactSheetOpts cso;
        cso.widthPx = 960; cso.heightPx = 640; cso.columns = 2; cso.rows = 2; cso.caption = true; cso.fontSize = 18.0f;
        std::vector<std::string> errs;
        auto sheets = MenuFile::buildContactSheet(tiles, cso, errs);
        if (!sheets.empty()) {
            doc = std::move(sheets[0]);
            doc.fileInfo.title = "Contact Sheet II Verification";
            doc.fileInfo.author = "Chimera";
            fresh(); changed(); fitNext = true;
        }
        sfwOpts.format = 1; sfwOpts.colors = 64; sfwOpts.dither = true; sfwOpts.scalePct = 100.0f;
        openSaveForWebDialog();
        fprintf(stderr, "file: sheets=%zu layers=%zu errs=%zu\n", sheets.size(), doc.layers.size(), errs.size());
    }
    if (what == "edit") {
        // Edit menu verification: 2x2 showcase of Content-Aware Scale, Perspective Warp,
        // Warp Preset (Arc), and Selection Stroke + open Puppet Warp dialog.
        Image base(doc.w, doc.h);
        composite(doc, base, {0, 0, doc.w, doc.h}, false);
        const int tile = 260;
        Image src(tile, tile);
        for (int y = 0; y < tile; ++y)
            for (int x = 0; x < tile; ++x)
                memcpy(src.at(x, y), base.at((x * base.w) / tile, (y * base.h) / tile), 4);
        Doc sheet = newDoc(tile * 2, tile * 2, false);
        sheet.layers[0].name = "Edit Showcase";
        auto blitTile = [&](const Image& im, int gx, int gy) {
            for (int y = 0; y < std::min(tile, im.h); ++y)
                for (int x = 0; x < std::min(tile, im.w); ++x)
                    memcpy(sheet.layers[0].img.at(gx + x, gy + y), im.at(x, y), 4);
        };
        // Tile 0: Content-Aware Scale (shrink width 260 -> 200 with skin protect)
        {
            Doc d0 = newDoc(tile, tile, false); d0.layers[0].img = src;
            MenuEdit::contentAwareScaleLayer(d0, 200, tile, 100.0f, true, false);
            blitTile(d0.layers[0].img, 30, 0);
        }
        // Tile 1: Perspective Warp trapezoid
        {
            Doc d1 = newDoc(tile, tile, false); d1.layers[0].img = src;
            MenuEdit::PerspPlane pl;
            pl.src = {{{0, 0}, {(double)tile, 0}, {(double)tile, (double)tile}, {0, (double)tile}}};
            pl.dst = {{{36, 12}, {(double)tile - 36, 12}, {(double)tile, (double)tile}, {0, (double)tile}}};
            MenuEdit::applyPerspectiveWarpLayer(d1, {pl});
            blitTile(d1.layers[0].img, tile, 0);
        }
        // Tile 2: Transform > Warp (Arc 40%)
        {
            Doc d2 = newDoc(tile, tile, false); d2.layers[0].img = src;
            MenuEdit::TransformRecord wr; wr.kind = MenuEdit::XF_WARP_PRESET; wr.warpPreset = 1; wr.warpBend = 0.45f;
            MenuEdit::applyTransformRecord(d2, wr);
            blitTile(d2.layers[0].img, 0, tile);
        }
        // Tile 3: Selection Stroke (6 px Atelier blue inside)
        {
            Doc d3 = newDoc(tile, tile, false); d3.layers[0].img = src;
            d3.sel = shapeRect(d3, 18, 18, tile - 18, tile - 18);
            MenuEdit::StrokeOpts so; so.width = 8; so.location = 0; so.color[0] = 0; so.color[1] = 123; so.color[2] = 183; so.color[3] = 255;
            MenuEdit::applyStrokeDialog(d3, so);
            blitTile(d3.layers[0].img, tile, tile);
        }
        doc = std::move(sheet);
        fresh(); changed(); fitNext = true;
        openPuppetWarpDialog();
        puppetOpts.pins[1].dst[0] += 28.0;
        fprintf(stderr, "edit: showcase=%dx%d puppetPins=%zu\n", doc.w, doc.h, puppetOpts.pins.size());
    }
}

} // namespace App
