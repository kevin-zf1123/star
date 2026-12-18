#include "preference_settings.hpp"
#include "retas/application_preferences.hpp"
#include <QMap>
#include <QStringList>
#include <QPoint>
#include <QRect>
#include <QRegularExpression>
#include <bit>
#include <limits>

namespace paintman {
namespace {
struct PluginField {QString owner;int offset,size,first,second;};
std::optional<PluginField> plugin_field(const QString& path){
    if(path=="export/bmp/force24")return PluginField{"bmp",0,4,1,0};
    if(path=="export/jpeg/quality")return PluginField{"jpg",0,4,100,0};
    if(path=="export/sgi/compressed")return PluginField{"sgi",0,4,1,0};
    if(path=="export/png/filter")return PluginField{"png",0,8,8,0};
    if(path=="export/png/16bit")return PluginField{"png",4,8,8,0};
    if(path=="export/tga/compressed")return PluginField{"tga",0,8,1,24};
    if(path=="export/tga/depth")return PluginField{"tga",4,8,1,24};
    if(path=="export/yuv/interlaced")return PluginField{"yuv",0,8,0,0};
    if(path=="export/yuv/pal")return PluginField{"yuv",4,8,0,0};
    return {};
}
QByteArray plugin_defaults(const PluginField& p){retas::Writer w(retas::Endian::Little);w.i32(p.first);if(p.size==8)w.i32(p.second);return QByteArray(reinterpret_cast<const char*>(w.data.data()),p.size);}
struct Field {QString owner,key,type;};
const QMap<QString,QString> filter_labels{
    {"Filter/FilterHue/Hue","FilterHueValue"},{"Filter/FilterHue/Saturation","FilterSaturationValue"},
    {"Filter/FilterHue/Brightness","FilterBrightnessValue"},{"Filter/FilterColorBalance/ColorBalanceRed","FilterRedLevel"},
    {"Filter/FilterColorBalance/ColorBalanceGreen","FilterGreenLevel"},{"Filter/FilterColorBalance/ColorBalanceBlue","FilterBlueLevel"},
    {"Filter/FilterColorBalance/ColorBalanceKeepFlag","FilterKeepFlag"},{"Filter/FilterUnSharpMask/UnSharpMaskRange","FilterUnSharpMaskRange"},
    {"Filter/FilterUnSharpMask/UnSharpMaskContain","FilterUnSharpMaskContain"},{"Filter/FilterUnSharpMask/UnSharpMaskStrong","FilterUnSharpMaskStrong"}
};
std::optional<std::filesystem::path> root;
retas::NativePreferenceEncoding encoding{65001};
QMap<QString,QVariant> pending;
QMap<QString,QString> schema(){
    QMap<QString,QString> out;
    const auto add=[&](const char* owner,const char* fields){
        for(const auto& field:QString::fromLatin1(fields).split(' ',Qt::SkipEmptyParts)){
            const auto parts=field.split(':');out[QString::fromLatin1(owner)+'/'+parts[0]]=parts[1];
        }
    };
// Explicit native scalar fields. Composite/raw owners use their own codecs.
    add("Tool/LinePushTool","LinePushType:i32 PushAreaSizeMm:f64 PushAreaSizePx:i32 PushPower:i32");
    add("Tool/PenTool","CurrentSet:i32");
    for(int i=0;i<3;++i){
        const auto suffix="-"+QString::number(i);
        for(const auto key:{"PenWidthMm","InLengthMm","OutLengthMm"})out["Tool/PenTool/"+QString(key)+suffix]="f64";
        for(const auto key:{"PenWidthPx","PressureOn","SamplingOn","SamplingLevel","DirectDraw","SharpenCorner",
                            "InOn","OutOn","InLengthPx","OutLengthPx","MagnetOn","MagnetPower"})out["Tool/PenTool/"+QString(key)+suffix]="i32";
    }
    add("Tool/BrushTool", "PenWidthMm:f64 PenWidthPx:i32 SamplingOn:i32 SamplingLevel:i32 Pattern:u32 PressureOn:i32 MaskMode:i32");
    add("Tool/AirbrushTool", "PenWidthMm:f64 PenWidthPx:i32 Hardness:i32 Interval:i32 FadeOn:i32 FadeStep:i32 PressureOn:i32 PressureOnOpacity:i32 AirbrushOn:i32");
    add("Tool/EraserTool", "CurrentSet:i32 PenWidthMm-0:f64 PenWidthPx-0:i32 PressureOn-0:i32 SyncViewScale-0:i32 VecEraserType-0:i32 Pattern-0:u32 PenWidthMm-1:f64 PenWidthPx-1:i32 PressureOn-1:i32 SyncViewScale-1:i32 VecEraserType-1:i32 Pattern-1:u32");
    add("Tool/ZoomTool", "Mode:i32 Drag:i32 Snap:i32 ShowGuideLine:i32");
    add("Tool/LineTool", "PenWidthMm:f64 PenWidthPx:i32 InOn:i32 InLengthMm:f64 InLengthPx:i32 OutOn:i32 OutLengthMm:f64 OutLengthPx:i32 MagnetOn:i32 MagnetPower:i32 AngleLock:i32 PatternRect:i32");
    add("Tool/PolylineTool", "Curve:i32 CloseShape:i32 CreateLine:i32 PenColor:u64 PenWidthMm:f64 PenWidthPx:i32 CreateFill:i32 FillColor:u64 MagnetOn:i32 MagnetPower:i32 AngleLock:i32");
    add("Tool/ShapeTool", "ShapeType:i32 PolygonPoints:i32 CreateLine:i32 PenColor:u64 PenWidthMm:f64 PenWidthPx:i32 CreateFill:i32 FillColor:u64 MagnetOn:i32 MagnetPower:i32 HVRateLock:i32 RateWidth:f64 RateHeight:f64 StartCenter:i32 UseRotate:i32 AngleLock:i32");
    add("Tool/SelectLassoTool", "Lasso:i32 CreateType:i32 MoveImage:i32 ShrinkType:i32 ExpandOn:i32 ExpandDistMm:f64 ExpandDistPx:i32");
    add("Tool/SelectRectTool", "ShapeType:i32 HVRateLock:i32 RateWidth:f64 RateHeight:f64 StartCenter:i32 UseRotate:i32 AngleLock:i32 CreateType:i32 MoveImage:i32 ShrinkType:i32 ExpandOn:i32 ExpandDistMm:f64 ExpandDistPx:i32");
    add("Tool/SelectTraceTool", "PenWidthMm:f64 PenWidthPx:i32 PressureOn:i32 SyncViewScale:i32 Pattern:u32");
    add("Tool/SelectWandTool", "CloseGapOn:i32 CloseGapDistMm:f64 CloseGapDistPx:i32 ColorMargin:i32");
    add("Tool/BlurTool", "BlurSizeMm:f64 BlurSizePx:i32 PenType:i32 PenWidthMm:f64 PenWidthPx:i32 PressureOn:i32 SyncViewScale:i32");
    add("Tool/DustTool", "DustType:i32 DustSizeMm:f64 DustSizePx:i32 PenType:i32 PenWidthMm:f64 PenWidthPx:i32 PressureOn:i32 SyncViewScale:i32");
    add("Tool/JointLineTool", "GapMm:f64 GapPx:i32 JointLineWidthMm:f64 JointLineWidthPx:i32 SmoothVectorWidth:i32 SmoothDistMm:f64 SmoothDistPx:i32 GatherVectorEdge:i32 SmoothLine:i32 PenType:i32 PenWidthMm:f64 PenWidthPx:i32 PressureOn:i32 SyncViewScale:i32");
    add("Tool/LineColorTool", "WholeVector:i32 PenType:i32 PenWidthMm:f64 PenWidthPx:i32 PressureOn:i32 SyncViewScale:i32");
    add("Tool/LineSmoothTool", "SmoothLevel:i32 SmoothCorner:i32 WholeLine:i32 PenType:i32 PenWidthMm:f64 PenWidthPx:i32 PressureOn:i32 SyncViewScale:i32");
    add("Tool/LineVolumeTool", "Type:i32 AddMm:f64 AddPx:i32 SubMm:f64 SubPx:i32 Mult:f64 Div:f64 ConstMm:f64 ConstPx:i32 WholeLine:i32 PenType:i32 PenWidthMm:f64 PenWidthPx:i32 PressureOn:i32 SyncViewScale:i32");
    add("Tool/AirBrushEffectTool", "EffectSizeMm:f64 EffectSizePx:i32");
    add("Tool/SpuitTool", "GetFrom:i32");
    add("Tool/StampTool", "PenWidthMm:f64 PenWidthPx:i32 Hardness:i32 Interval:i32 MaskMode:i32 Pattern:u32 PressureOn:i32 PressureOnOpacity:i32");
    add("Tool/TextTool", "DirectionText:i32 Operation:i32");
    add("Tool/SpreadFillTool", "PenWidthMm:f64 PenWidthPx:i32 EffectChoice:i32 DragClosedArea:i32");
    add("Tool/BucketTool", "CurrentSet:i32 IncludeFill:i32 WholeVector:i32 CloseGapOn:i32 CloseGapDistMm:f64 CloseGapDistPx:i32 ColorMargin:i32 UseLightLine:i32 UseLightColor:i32 StopIfLeaked:i32 IncludeColor0:i32 IncludeColor1:i32 IncludeColor2:i32 IncludeColor3:i32 IncludeColor4:i32 IncludeColor5:i32 CustomColor3:u64 CustomColor4:u64 CustomColor5:u64 IncludeFill-0:i32 WholeVector-0:i32 CloseGapOn-0:i32 CloseGapDistMm-0:f64 CloseGapDistPx-0:i32 ColorMargin-0:i32 UseLightLine-0:i32 UseLightColor-0:i32 StopIfLeaked-0:i32 FillSeparated-0:i32 IncludeColor0-0:i32 IncludeColor1-0:i32 IncludeColor2-0:i32 IncludeColor3-0:i32 IncludeColor4-0:i32 IncludeColor5-0:i32 CustomColor3-0:u64 CustomColor4-0:u64 CustomColor5-0:u64 IncludeFill-1:i32 WholeVector-1:i32 CloseGapOn-1:i32 CloseGapDistMm-1:f64 CloseGapDistPx-1:i32 ColorMargin-1:i32 UseLightLine-1:i32 UseLightColor-1:i32 StopIfLeaked-1:i32 FillSeparated-1:i32 IncludeColor0-1:i32 IncludeColor1-1:i32 IncludeColor2-1:i32 IncludeColor3-1:i32 IncludeColor4-1:i32 IncludeColor5-1:i32 CustomColor3-1:u64 CustomColor4-1:u64 CustomColor5-1:u64");
    add("Tool/CloseFillTool", "OnlyTransparent:i32 IncludeFill:i32 WholeVector:i32 IncludeColor0:i32 IncludeColor1:i32 IncludeColor2:i32 IncludeColor3:i32 IncludeColor4:i32 IncludeColor5:i32 CustomColor3:u64 CustomColor4:u64 CustomColor5:u64 IncludeFill-0:i32 WholeVector-0:i32 IncludeColor0-0:i32 IncludeColor1-0:i32 IncludeColor2-0:i32 IncludeColor3-0:i32 IncludeColor4-0:i32 IncludeColor5-0:i32 CustomColor3-0:u64 CustomColor4-0:u64 CustomColor5-0:u64");
    add("Data/AppColor", "ForegroundColor:u64 BackgroundColor:u64 UseAlpha:i32");
    add("Data/AppPath", "RecentPathCount:i32");
    add("Data/AppVecSetting", "VecAntiAlias:i32 VecCenterLine:i32 VecEdgePoint:i32 VecselectType:u32");
    add("Data/NewCelDlg", "CelResolution:f64 CelNewLayerType:u32 CelNewLayerBitCount:u32 CelSizeType:i32");
    add("Data/ColorPalette", "CurrentSample:i32 ColorMode:u16 ColorCount:i32 Color1:u64 Color2:u64 Color3:u64 Color4:u64 Color5:u64 Color6:u64 Color7:u64 Color8:u64 Color9:u64 Color10:u64 Color11:u64 Color12:u64 Color13:u64 Color14:u64 Color15:u64 Color16:u64 Color17:u64 Color18:u64 Color19:u64 Color20:u64 Color21:u64 Color22:u64 Color23:u64 Color24:u64 Color25:u64 Color26:u64 Color27:u64 Color28:u64 Color29:u64 Color30:u64 Color31:u64 Color32:u64 Color33:u64 Color34:u64 Color35:u64 Color36:u64 Color37:u64 Color38:u64 Color39:u64 Color40:u64 Color41:u64 Color42:u64 Color43:u64 Color44:u64 Color45:u64 Color46:u64 Color47:u64 Color48:u64 Color49:u64 Color50:u64 Color51:u64 Color52:u64 Color53:u64 Color54:u64 Color55:u64 Color56:u64 Color57:u64 Color58:u64 Color59:u64 Color60:u64 Color61:u64 Color62:u64 Color63:u64 Color64:u64 Color65:u64 Color66:u64 Color67:u64 Color68:u64 Color69:u64 Color70:u64 Color71:u64 Color72:u64 Color73:u64 Color74:u64 Color75:u64 Color76:u64 Color77:u64 Color78:u64 Color79:u64 Color80:u64");
    add("Data/CelPrintSetting", "SizeType:i32 PosType:i32 ListSize:i32");
    add("Data/ScorePringSettingDlg", "ScorePrint3Sec:i32 ScorePrintAllFrame:i32");
    add("Data/TextDlg", "FontName:str FontSize:i32 TextColor:u32 LineColor:u32");
    add("Data/SelectExpand", "ExpandMm:f64 ExpandPx:i32");
    add("Data/SelectShrink", "ExpandMm:f64 ExpandPx:i32");
    add("Filter/BlurGauss", "BlurGaussValueMM:f64 BlurGaussValuePX:i32");
    add("Filter/FilterColorBalance", "ColorBalanceRed:f64 ColorBalanceGreen:f64 ColorBalanceBlue:f64 ColorBalanceKeepFlag:i32");
    add("Filter/Contrast", "Contrast:i32 Brightness:i32");
    add("Filter/Dust", "DustType:i32 DustSizeMm:f64 DustSizePx:i32");
    add("Filter/FilterHue", "Hue:f64 Saturation:f64 Brightness:f64");
    add("Filter/FilterUnSharpMask", "UnSharpMaskRange:i32 UnSharpMaskContain:i32 UnSharpMaskStrong:i32");
    add("ColorChartPalette/ColorChartPaletteA", "ColorChartPath:path ColorChartPaletteVisivle:i32");
    add("ColorChartPalette/ColorChartPaletteB", "ColorChartPath:path ColorChartPaletteVisivle:i32");
    add("ColorChartPalette/ColorChartPaletteC", "ColorChartPath:path ColorChartPaletteVisivle:i32");
    add("ColorChartPalette/ColorChartPaletteD", "ColorChartPath:path ColorChartPaletteVisivle:i32");
    add("ColorChartPalette/ColorChartPaletteE", "ColorChartPath:path ColorChartPaletteVisivle:i32");


    add("Data/AppColor", "ForegroundColor:u64 BackgroundColor:u64 UseAlpha:i32");
    add("Data/AppPath", "RecentPathCount:i32");
    add("Data/AppVecSetting", "VecAntiAlias:i32 VecCenterLine:i32 VecEdgePoint:i32 VecselectType:u32");
    add("Data/NewCelDlg", "CelDescription:i32 CelResolution:f64 CelNewLayerType:u32 CelNewLayerBitCount:u32 CelMaxUpFrame:f64 CelFramePos:u32 CelSizeType:i32 CelUnit:i32 CelImageWidth:raw24 CelImageHeight:raw24 CelRateHorizontal:f64 CelRateVertical:f64");
    add("Data/ChangeCelSizeDlg", "ChangeSizeUnit:i32");
    add("Data/ChangeCelResoDlg", "ChangeSizeUnit:i32 Resample:i32");
    add("Data/NewLayerDlg", "LayerName:str LayerType:u32 LayerColor:u32 LayerBitCount:i32 MakeBorder:i32");
    add("Data/NewPlaneDlg", "PlaneName:str LayerType:u32 PlaneType:u32 PlaneColor:u32 PlaneBitCount:i32");
    add("Data/ImageFileDlg", "OpenFilePreview:i32 SaveFileWhiteBack:i32");
    add("Data/CelPrintSetting", "SizeType:i32 PosType:i32 ListSize:i32");
    add("Data/CelView", "CelView:i32");
    add("Data/LayerPalette", "LayerViewHeight:i32");
    add("Data/ColorLocator", "Scale:i32 Unit:i32 AutoScroll:i32 ShowCoordinates:i32");
    add("Data/ColorPalette", "CurrentSample:i32 ColorMode:u16 ColorCount:i32");
    add("Data/LightTablePalette", "Sequence:i32 ClearCurrentTable:i32 HiQualityRotateImage:i32 AutoOpacity:i32 OpacityMax:i32 OpacityDown:i32 SeeThrough:i32 PutOrgImage:i32 3DSync:i32 3DStep:i32");
    add("Data/SubPalette", "Offset:point Scale:i32 AutoLoad:i32 SinkScroll:i32 AddColor:i32 LastImagePath:path");
    add("Data/TitleRecord", "RecCount:i32 Fixed:i32");
    add("Data/BrowseSettingDlg", "FileType:u32 LayerType:u32 BitCount:i32 MoveTrash:i32 ShowAlertOnDelete:i32 WriteThumbnail:i32 LinkHScroll:i32");
    add("Data/NewPantCutDlg", "AutoName:i32 Unit:i32 PresetIndex:i32 CreateScore:i32 ValidPaper:i32 Length:i32 LayerCount:i32 NameType:i32 ADDBGLayer:i32 FolderPath:path FolderName:str Title:str StoryNumber:str CutNumber:str Scene:str Memo:str");
    add("Data/NewPantCutDlg/AnimationPaper", "PaperName:str PaperUnit:i32 PaperResolution:f64 PaperStandardFrameSizeWidth:raw24 PaperStandardFrameSizeHeight:raw24 PaperMarginLeft:raw24 PaperMarginTop:raw24 PaperMarginRight:raw24 PaperMarginBottom:raw24 PaperTVFrameMarginLeft:raw24 PaperTVFrameMarginTop:raw24 PaperTVFrameMarginRight:raw24 PaperTVFrameMarginBottom:raw24");
    add("Data/Browser", "BrowsePathCount:i32 FolderPath:path WindowPlacement:raw44 SeparatorHorz:i32 SeparatorVert:i32 ShowTreeView:i32 ActivateTab:i32 ListViewMode:i32 ListSort:u16 ListSeparateName:i32 ListSeparateSize:i32 ListSeparateType:i32 ListSeparateTime:i32");
    add("Data/NewScoreDlg", "AddBGLayer:i32 Length:i32 LayerCount:i32 CurrentFrame:i32 CurrentLayer:i32 FPS:u16 FrameDisp:u16 GuideLine:u16 Page:u16 Scene:raw8 CutNumber:raw8");
    add("Data/ScorePenTool", "PenWidth:i32 ColorIndex:i32");
    add("Data/ScoreEraserToolDlg", "EraserWidth:i32");
    add("Data/ScoreInsertLayerDlg", "InsertForward:i32 InsertCelLayer:i32");
    add("Data/ScoreInsertFrameDlg", "InsertCount:i32 InsertForward:i32 MoveOjects:i32");
    add("Data/ScoreDeleteFrameDlg", "DeleteCount:i32 MoveOjects:i32");
    add("Data/ExportSwfFromScoreDlg", "ExportSwfKeyAnimation:i32 ExportSwfInbetween:i32 ExportSwfFolderPath:path");
    add("Data/ScorePringSettingDlg", "ScorePrint3Sec:i32 ScorePrintAllFrame:i32");
    add("Data/ScoreAutoInputDlg", "ScoreInputStart:u32 ScoreInputEnd:u32 ScoreInputCount:i32 ScoreInputRepeat:i32");
    add("Data/PressureSetting", "CtrlCount:i32");
    add("Data/LightTable", "SetCount:i32");
    add("Data/TextDlg", "FontName:str FontSize:i32 TextColor:u32 LineColor:u32");
    add("Data/SelectExpand", "ExpandMm:f64 ExpandPx:i32");
    add("Data/CreateShadowLayerDlg", "Dense:i32 JointLine:i32 JointGapMm:f64 JointGapPx:i32 RasterNormal:i32");
    add("Data/MotionCheckDlg", "Scale:f64 Pause:i32 PauseTime:i32 ShowLightTable:i32 SelectedArea:i32 BGColor:u32 BlankColor:u32 ShowScoreLayer:u16 ShowVoice:i32 PlaySound:i32 Darken:i32 FPSIndex:i32 ShowShadowLayer:i32 ShowAll:i32");
    add("BatchPaletteView","BatchPalette_Separate1:i32 BatchPalette_CurrentSet:i32 BatchPalette_CurrentSetList:i32");
    add("Data/NameRecord", "RecCount:i32 Fixed:i32");
    add("Filter/ToneCurve", "Interpolation:i32 CtrlCount1:i32 CtrlCount2:i32 CtrlCount3:i32 CtrlCount4:i32");
    for(int channel=1;channel<=4;++channel){for(const auto* key:{"High","Low","OutHigh","OutLow","Gamma"})out["Filter/Level/"+QString(key)+QString::number(channel)]=QString(key)=="Gamma"?"f64":"i32";for(int point=1;point<=32;++point)out[QString("Filter/ToneCurve/Ctrl%1%2").arg(channel).arg(point)]="point";}
    add("Tool/ToolMng", "GroupCount:i32 CurrentGroup:i32");
    for(const auto* owner:{"bmp","jpg","sgi"})add(owner,"FPIData:raw4");
    for(const auto* owner:{"png","tga","yuv"})add(owner,"FPIData:raw8");
    add("svd","FPIData:raw24");
    for(const auto* root:{"Data/ExportRasterFileDlg","Data/ExportSwfFileDlg"}){
        add(root,"SizeType:i32 SizeWidth:i32 SizeHeight:i32 RatioType:i32 Resolution:f64 ExportWhole:i32 ExportLayout:i32 ExportKeyAnimation:i32 ExportInbetween:i32 ExportBG:i32 RegistedScore:i32 EnableScoreLayer:i32 CoreRETASScore:i32 NoCreateNoImageFolder:i32 ScoreImage:i32 ExportFolderPath:path ExportFileType:u32 WhiteBack:i32");
        for(int profile=0;profile<5;++profile){
            for(const auto* field:{"Draw","Paint","RasterNormal","Draft","Modify","Indicate","Shadow","Select","Mask","Text","CameraFrame","Shape","Ruler","Grid","Guide","VanishingPt","ChangeMainLineColor","TraceType","TraceValue","JointLine","TraceTypeRaster","TraceTypeVector","TraceValueRaster","TraceValueVector"})out[QString(root)+"/"+field+QString::number(profile)]="i32";
            out[QString(root)+"/MainLineColor"+QString::number(profile)]="u64";out[QString(root)+"/JointGap"+QString::number(profile)]="f64";
        }
    }

    for(const auto* suffix:{"OpenImage","SaveImage","ExportImage","OpenChart","SaveChart","OpenScore","SaveScore","OpenSub","General","LightTable","BatchFile","BatchFolder","OpenColor","SaveColor","SaveRamPreview"})add(("InitialFolder/"+QString(suffix)).toLatin1().constData(),"InitialFolderPath:path InitialFolderIndex:i32");
    for(const auto* owner:{"TransformDlg","LightTableImageSettingDlg","TanishingPointDlg"})add(owner,"DialogLeft:i32 DialogTop:i32");
    add("WindowPlacement/MainFrm","wndpl:raw44 StatusBarVisible:i32");
    add("WindowPlacement/PalettePlacement","PaletteCount:i32");
    for(const auto* suffix:{"LayerPalette","ToolOptionPalette","ToolPalette","ColorChartPaletteA","ColorChartPaletteB","ColorChartPaletteC","ColorChartPaletteD","ColorChartPaletteE","ColorLocator","ColorPalette","LightTablePalette","Previewer","SubPalette","BatchPalette"})add(("WindowPlacement/"+QString(suffix)).toLatin1().constData(),"Visible:i32 Shade:i32 WindowRect:rect");

    for(const auto& [key,value]:retas::default_application_preferences())
        out["PrefInfo/"+QString::fromStdString(key)]=std::holds_alternative<std::int32_t>(value)?"i32":std::holds_alternative<std::uint64_t>(value)?"u64":std::holds_alternative<double>(value)?"f64":"str";
    for(auto i=filter_labels.begin();i!=filter_labels.end();++i){
        const auto owner=i.key().left(i.key().lastIndexOf('/'));
        out[owner+'/'+i.value()]=out.take(i.key());
    }
    return out;
}
std::optional<Field> field(QString path){
    static const auto fields=schema();
    const auto slash=path.lastIndexOf('/');QString owner=path.left(slash),key=path.mid(slash+1);
    if(path=="VecselectType"||path=="VecAntiAlias"||path=="VecCenterLine"||path=="VecEdgePoint"){owner="Data/AppVecSetting";key=path;}
    else if(owner=="Data"&&(key=="CelNewLayerType"||key=="CelNewLayerBitCount"||key=="CelResolution"))owner="Data/NewCelDlg";
    else if(owner=="TextDlg/Data")owner="Data/TextDlg";
    else if(owner=="LightMoveTool")owner="Tool/ZoomTool";
    else if(!owner.contains('/')&&owner.endsWith("Tool"))owner="Tool/"+owner;
    else if(owner=="AppColor"||owner=="AppPath"||owner=="ColorPalette"||owner=="TextDlg"||owner=="CelPrintSetting"||owner=="ScorePringSettingDlg"||owner=="SelectExpand"||owner=="SelectShrink")owner="Data/"+owner;
    key=filter_labels.value(owner+'/'+key,key);
    QString type=fields.value(owner+'/'+key);
    const auto member_type=[&](const QString& specification){for(const auto& item:specification.split(' ')){const auto pair=item.split(':');if(pair[0]==key)return pair[1];}return QString{};};
    if(QRegularExpression("^Data/(LightTable|LightTableSet)/TableSet[1-9][0-9]{0,2}$").match(owner).hasMatch())
        type=member_type("TableCount:i32 SetName:str AllOpacity:i32 CenterY:raw24 CenterX:raw24 OnlyLine:i32 OnlyPaint:i32 RecentFilePath:path");
    if(QRegularExpression("^Data/(LightTable|LightTableSet)/TableSet[1-9][0-9]{0,2}/Table[1-9][0-9]{0,3}$").match(owner).hasMatch())
        type=member_type("Visible:i32 Opacity:i32 Resolution:f64 OffsetY:raw24 OffsetX:raw24 Scale:i32 Angle:i32 MonotoneColor:u32 Flags:u32 ViewLayers:u32 FileTime:str Path:path Path3D:path 3DInfo:i32");
    if((owner=="Data/NameRecord"||owner=="Data/TitleRecord")&&QRegularExpression("^Record([1-9]|10)$").match(key).hasMatch())type="str";
    if(owner=="Tool/ToolMng"&&QRegularExpression("^(ToolCount|CurrentTool)[1-9][0-9]{0,2}$").match(key).hasMatch())type="i32";

    if(owner=="Data/Browser"&&QRegularExpression("^BrowsePath[1-9][0-9]{0,3}$").match(key).hasMatch())type="path";
    if(QRegularExpression("^WindowPlacement/PalettePlacement/PalettePlacement[0-9]+$").match(owner).hasMatch())type=member_type("Kind:u32 WindowRect:rect Visible:i32 Shade:i32");
    if(owner=="Data/AppPath"&&key.startsWith("RecentPath")){
        bool valid{};const auto index=key.mid(10).toUInt(&valid);if(valid&&index<8192&&index%2==0)type="path";
    }
    if(owner=="Data/CelPrintSetting"&&key.startsWith("NotPrint-")){bool valid{};const auto index=key.mid(9).toUInt(&valid);if(valid&&index<4096)type="u32";}
    if(type.isEmpty())return {};return Field{owner,key,type};
}
QString qualified(const QSettings& settings,const QString& key){return settings.group().isEmpty()?key:settings.group()+'/'+key;}
std::string owner_key(const Field& f){return QString(f.owner).replace('/','\\').toStdString();}
retas::Bytes payload(const Field& f,const QVariant& value){
    bool valid{};
    if(f.type.startsWith("raw")){const auto bytes=value.toByteArray();if(bytes.size()!=f.type.mid(3).toInt())throw std::invalid_argument("Incorrect native preference byte width");return retas::Bytes(bytes.begin(),bytes.end());}
    if(f.type=="point"){const auto point=value.toPoint();retas::Writer w;w.i32(point.x());w.i32(point.y());return w.data;}
    if(f.type=="rect"){const auto rect=value.toRect();retas::Writer w;w.i32(rect.left());w.i32(rect.top());w.i32(rect.x()+rect.width());w.i32(rect.y()+rect.height());return w.data;}
    if(f.type=="f64"){const auto n=value.toDouble(&valid);if(valid)return retas::pref_f64_payload(n);}
    else if(f.type=="u64"){const auto n=value.toULongLong(&valid);if(valid)return retas::pref_u64_payload(n);}
    else if(f.type=="i32"){const auto n=value.toLongLong(&valid);if(valid&&n>=INT32_MIN&&n<=INT32_MAX)return retas::pref_i32_payload(std::int32_t(n));}
    else if(f.type=="u32"||f.type=="u16"){
        const auto signed_value=value.toLongLong(&valid);
        const auto n=static_cast<std::uint64_t>(signed_value);
        if(valid&&((f.type=="u16"&&signed_value>=0&&n<=UINT16_MAX)||(f.type=="u32"&&signed_value>=INT32_MIN&&signed_value<=std::int64_t(UINT32_MAX)))){
            retas::Writer w;if(f.type=="u16")w.u16(std::uint16_t(n));else w.u32(std::uint32_t(n));return w.data;
        }
    }else return retas::encode_native_preference_text(value.toString().toUtf8().toStdString(),encoding);
    throw std::invalid_argument("Invalid preference value: "+f.key.toStdString());
}
}
void configure_native_preferences(std::optional<std::filesystem::path> path,retas::NativePreferenceEncoding e){
    if(!pending.empty())throw std::logic_error("Flush native preferences before switching roots");
    if(path&&path->empty())throw std::invalid_argument("Native preference root must not be empty");
    // Validate the profile even when no owner has been read yet.
    (void)retas::encode_native_preference_text("",e);root=std::move(path);encoding=e;
}
std::optional<std::filesystem::path> native_preferences_root(){return root;}
retas::NativePreferenceEncoding native_preferences_encoding(){return encoding;}
void invalidate_native_preferences(){if(!pending.empty())throw std::logic_error("Unflushed native preferences");}
QVariant preference_value(const QSettings& settings,const QString& key,const QVariant& fallback){
    if(root)if(auto p=plugin_field(qualified(settings,key))){
        QSettings ungrouped(settings.fileName(),settings.format());
        const auto value=preference_value(ungrouped,p->owner+"/FPIData");
        if(!value.isValid())return retas::NativePreferenceHost::open(*root,p->owner.toStdString(),1,encoding)?fallback:settings.value(key,fallback);
        const auto bytes=value.toByteArray();if(bytes.size()!=p->size)return fallback;
        retas::Reader reader(std::span(reinterpret_cast<const std::uint8_t*>(bytes.data()+p->offset),4),retas::Endian::Little);return reader.i32();
    }
    const auto f=root?field(qualified(settings,key)):std::nullopt;
    if(!f)return settings.value(key,fallback);
    const auto path=f->owner+'/'+f->key;
    if(pending.contains(path))return pending.value(path);
    auto host=retas::NativePreferenceHost::open(*root,owner_key(*f),1,encoding);
    if(!host)return settings.value(key,fallback); // explicit compatibility import from existing settings
    if(f->type=="str"||f->type=="path"){
        const auto bytes=host->string_value(retas::ascii(f->key.toStdString()));host->close();
        return bytes?QVariant(QString::fromStdString(retas::decode_native_preference_text(*bytes,encoding))):fallback;
    }
    const int width=f->type.startsWith("raw")?f->type.mid(3).toInt():f->type=="rect"?16:f->type=="u16"?2:(f->type=="point"||f->type=="u64"||f->type=="f64")?8:4;
    auto found=host->lookup(retas::ascii(f->key.toStdString()),width);
    if(found.status==retas::PrefLookupStatus::Missing&&f->owner.startsWith("Filter/")){
        // Earlier rebuilds used the Qt key as a native record label.
        const auto old_path=filter_labels.key(f->key);
        if(old_path.startsWith(f->owner+'/'))found=host->lookup(retas::ascii(old_path.section('/',-1).toStdString()),width);
    }
    if(found.status!=retas::PrefLookupStatus::Found)return fallback;
    if(f->type.startsWith("raw"))return QByteArray(reinterpret_cast<const char*>(found.payload.data()),int(found.payload.size()));
    retas::Reader r(found.payload);
    if(f->type=="point"){const auto x=r.i32(),y=r.i32();return QPoint(x,y);}
    if(f->type=="rect"){const auto x=r.i32(),y=r.i32(),right=r.i32(),bottom=r.i32();if(std::int64_t(right)-x>INT_MAX||std::int64_t(bottom)-y>INT_MAX||right<x||bottom<y)return fallback;return QRect(x,y,right-x,bottom-y);}

    if(f->type=="i32")return r.i32();if(f->type=="u32"){const auto n=r.u32();if(f->key=="Pattern"||f->key=="Pattern-0")return std::bit_cast<std::int32_t>(n);return n;}if(f->type=="u16")return r.u16();
    if(f->type=="u64")return QVariant::fromValue(qulonglong(r.u64()));return r.f64();
}
bool preference_contains(const QSettings& settings,const QString& key){return preference_value(settings,key).isValid();}
void set_preference_value(QSettings& settings,const QString& key,const QVariant& value){
    if(root)if(auto p=plugin_field(qualified(settings,key))){
        QSettings ungrouped(settings.fileName(),settings.format());
        auto bytes=preference_value(ungrouped,p->owner+"/FPIData",plugin_defaults(*p)).toByteArray();
        if(bytes.size()!=p->size)throw std::invalid_argument("Invalid plug-in preference block");
        if(!pending.contains(p->owner+"/FPIData")&&!retas::NativePreferenceHost::open(*root,p->owner.toStdString(),1,encoding))for(const auto& old_key:ungrouped.allKeys())if(auto previous=plugin_field(old_key);previous&&previous->owner==p->owner){
            bool valid{};const auto number=ungrouped.value(old_key).toInt(&valid);if(valid)for(int i=0;i<4;++i)bytes[previous->offset+i]=char(std::uint32_t(number)>>(i*8));
        }
        if(bytes.size()!=p->size)throw std::invalid_argument("Invalid plug-in preference block");
        bool valid{};const auto number=value.toLongLong(&valid);if(!valid||number<INT32_MIN||number>INT32_MAX)throw std::invalid_argument("Invalid plug-in preference number");
        for(int i=0;i<4;++i)bytes[p->offset+i]=char(std::uint32_t(number)>>(8*i));
        set_preference_value(ungrouped,p->owner+"/FPIData",bytes);return;
    }
    const auto f=root?field(qualified(settings,key)):std::nullopt;
    if(!f){settings.setValue(key,value);return;}
    (void)payload(*f,value);
    // First native publication imports the existing fields for this owner as
    // a unit. Otherwise writing one field would hide the old owner's remaining
    // QSettings fields as soon as the native directory exists.
    if(!retas::NativePreferenceHost::open(*root,owner_key(*f),1,encoding)){
        for(const auto& old_key:settings.allKeys())if(auto old=field(qualified(settings,old_key));old&&old->owner==f->owner){
            const auto path=old->owner+'/'+old->key;if(pending.contains(path))continue;
            const auto previous=settings.value(old_key);try{(void)payload(*old,previous);pending[path]=previous;}catch(const std::invalid_argument&){}
        }
    }
    pending[f->owner+'/'+f->key]=value;
}
void flush_native_preferences(){
    if(!root)return;
    while(!pending.empty()){
        const auto first=field(pending.firstKey());
        if(!first)throw std::logic_error("Unknown pending preference");
        const auto owner=first->owner;std::vector<std::pair<Field,retas::Bytes>> records;
        for(auto it=pending.cbegin();it!=pending.cend();++it){auto f=field(it.key());if(f&&f->owner==owner)records.emplace_back(*f,payload(*f,it.value()));}
        auto host=retas::NativePreferenceHost::open(*root,owner_key(*first),2,encoding);
        for(const auto& [f,bytes]:records){const auto label=retas::ascii(f.key.toStdString());if(f.type=="str"||f.type=="path")host->append_string(label,bytes);else host->append({label,bytes});}
        host->close();for(const auto& [f,bytes]:records)pending.remove(f.owner+'/'+f.key);
    }
}
}
