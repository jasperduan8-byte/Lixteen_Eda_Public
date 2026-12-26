// SPDX-License-Identifier: GPL-3.0-or-later
// Part of dialog_board_setup.cpp. Shares the existing draft and commit boundary.
#include <wx/stdpaths.h>
#include <wx/webview.h>
#include <wx/weakref.h>
#include <wx/timer.h>
#include <json_common.h>
#include <board.h>
#include <zone.h>
#include <pcb_painter.h>
#include <settings/settings_manager.h>
#include <pad.h>
#include <board_stackup_manager/board_stackup.h>
#include <thread>
#include <fstream>
#include <stdexcept>
#ifdef __WXMSW__
#include <winhttp.h>
#pragma comment(lib,"winhttp.lib")
#elif defined( __has_include )
#if __has_include( <curl/curl.h> )
#include <curl/curl.h>
#define VL_RULES_HAS_CURL 1
#endif
#endif

namespace vl_rules
{
using Json = nlohmann::json;
using Path = std::filesystem::path;
using Text = std::string;

static Text utf( const wxString& s ) { return s.ToStdString( wxConvUTF8 ); }
static wxString wxs( const Text& s ) { return wxString::FromUTF8( s ); }
static void require( bool valid, const char* reason )
{
    if( !valid )
        throw std::runtime_error( reason );
}

static Text read( const Path& path )
{
    if( !std::filesystem::exists( path ) )
        return {};

    std::ifstream in( path, std::ios::binary );
    require( in.good(), "无法读取原有文件，请检查文件权限。" );
    Text content( std::istreambuf_iterator<char>{ in }, {} );
    require( !in.bad(), "文件读取未完成。" );
    return content;
}

static void stage( const Path& path, const Text& content )
{
    std::ofstream out( lixteen::pcb::DrcDraftPath( path ), std::ios::binary | std::ios::trunc );
    out << content;
    out.close();
    require( out.good(), "无法暂存规则，请检查工程目录权限。" );
}

static std::array<int*,11> limits( BOARD_DESIGN_SETTINGS& d )
{
    return {{ &d.m_TrackMinWidth, &d.m_MinClearance, &d.m_ViasMinSize, &d.m_MinThroughDrill,
             &d.m_ViasMinAnnularWidth, &d.m_HoleClearance, &d.m_HoleToHoleMin,
             &d.m_CopperEdgeClearance, &d.m_SilkClearance, &d.m_MicroViasMinSize, &d.m_MicroViasMinDrill }};
}

static int iu( const Json& v )
{
    double mm = v.get<double>();
    require( mm >= 0 && mm <= 1000, "请核对尺寸范围。" );
    return KiROUND( mm * 1e6 );
}

static Json stackData( BOARD* board )
{
    auto& d = board->GetDesignSettings();
    BOARD_STACKUP stack( d.GetStackupDescriptor() );
    stack.SynchronizeWithBoard( &d );
    Json rows = Json::array(), mask = { 0., 0. };
    bool multi = false;
    for( auto* layer : stack.GetList() )
    {
        if( !layer->IsEnabled() )
            continue;
        double t = layer->GetThickness() / 1e6;
        if( layer->GetType() == BS_ITEM_TYPE_SOLDERMASK )
            mask[layer->GetBrdLayerId()==F_Mask ? 0 : 1] = t;
        if( layer->GetType() == BS_ITEM_TYPE_COPPER )
            rows.push_back( { { "k","Cu" }, { "mat","铜" }, { "t",t },
                              { "role",board->GetLayerType( layer->GetBrdLayerId() ) == LT_POWER ? "电源" : board->GetLayerType(layer->GetBrdLayerId())==LT_MIXED ? "混合" : "信号" } } );
        if( layer->GetType() == BS_ITEM_TYPE_DIELECTRIC )
        {
            for( int j=1; j<layer->GetSublayersCount(); ++j )
            {
                t += layer->GetThickness(j) / 1e6;
                multi = true;
            }
            rows.push_back( { { "k",layer->GetTypeName().Lower().Contains("prepreg") ? "PP" : "Core" },
                              { "mat",utf(layer->GetMaterial()) }, { "t",t },
                              { "dk",layer->GetEpsilonR() }, { "df",layer->GetLossTangent() } } );
        }
    }
    return { { "rows",rows }, { "mask",mask }, { "count",board->GetCopperLayerCount() },
             { "target",d.GetBoardThickness()/1e6 }, { "from",multi ? "含多片介质，请用高级设置编辑" : "当前板" },
             { "multi",multi } };
}

static void setStack( BOARD* board, const Json& stack )
{
    int count = stack.at("count").get<int>();
    require( count>=2 && count<=32 && count%2==0 && stack.at("rows").size()==size_t(2*count-1),
             "叠构层数或行数不匹配。" );
    require( count>=board->GetCopperLayerCount(), "减层涉及已有铜层，请用高级设置核对并迁移对象。" );
    require( !stackData(board).at("multi").get<bool>(), "请在高级设置中编辑含多片介质的叠构。" );
    auto& d = board->GetDesignSettings();
    BOARD_STACKUP out( d.GetStackupDescriptor() );
    BOARD_DESIGN_SETTINGS temp( nullptr, "" );
    temp = d;
    temp.SetCopperLayerCount( count );
    out.SynchronizeWithBoard( &temp );
    size_t n = 0;
    for( auto* layer : out.GetList() )
    {
        if( !layer->IsEnabled() )
            continue;
        if( layer->GetType()==BS_ITEM_TYPE_SOLDERMASK )
            layer->SetThickness( iu(stack.at("mask").at(layer->GetBrdLayerId()==F_Mask?0:1)) );
        if( layer->GetType()!=BS_ITEM_TYPE_DIELECTRIC && layer->GetType()!=BS_ITEM_TYPE_COPPER )
            continue;
        const auto& row=stack.at("rows").at(n++);
        int t=iu(row.at("t"));
        require( t>0, "铜层与介质厚度须大于零。" );
        layer->SetThickness(t);
        if( layer->GetType()==BS_ITEM_TYPE_DIELECTRIC )
        {
            layer->SetTypeName( row.at("k")=="PP" ? "prepreg" : "core" );
            layer->SetMaterial( wxs(row.at("mat")) );
            if( row.contains("dk") && row["dk"].is_number() )
                layer->SetEpsilonR( row.at("dk").get<double>() );
            if( row.contains("df") && row["df"].is_number() )
                layer->SetLossTangent( row.at("df").get<double>() );
        }
    }
    require( n==stack.at("rows").size(), "板层与模板不一致。" );
    int thickness=iu(stack.at("target"));
    require( thickness>0, "板厚须大于零。" );
    if( count!=board->GetCopperLayerCount() )
        board->SetCopperLayerCount(count);
    d.GetStackupDescriptor()=out;
    size_t index=0;
    for( PCB_LAYER_ID layer : board->GetEnabledLayers().CuStack() )
    {
        const auto& role=stack.at("rows").at(index).at("role");
        index+=2;
        if( layer!=F_Cu && layer!=B_Cu && (role!="信号" || board->GetLayerType(layer)==LT_MIXED || board->GetLayerType(layer)==LT_POWER) )
            board->SetLayerType(layer,role=="混合"?LT_MIXED:role=="地"||role=="电源"?LT_POWER:LT_SIGNAL);
    }
    d.m_HasStackup=true;
    d.SetBoardThickness(thickness);
}

static constexpr char beginMark[] = "# ViaLeap Rules v1 begin\n";
static constexpr char endMark[] = "# ViaLeap Rules v1 end\n";
static Json snapshot( PCB_EDIT_FRAME& frame, const Text& rules )
{
    BOARD* board=frame.GetBoard();
    auto ns=frame.Prj().GetProjectFile().NetSettings();
    Json data, classes=Json::array(), nets=Json::array(), areas=Json::array();
    data["theme"]=LixteenThemeModeKey( LixteenGetActiveThemeMode() );
    data["mil"]=frame.GetUserUnits()==EDA_UNITS::MILS;
    data["board"]=utf(wxFileName(board->GetFileName()).GetFullName());
    for( int* v : limits(board->GetDesignSettings()) )
        data["lim"].push_back(*v/1e6);
    auto pushClass=[&]( const std::shared_ptr<NETCLASS>& nc )
    {
        classes.push_back( { { "name",utf(nc->GetName()) }, { "width",nc->GetTrackWidth()/1e6 },
                             { "dia",nc->GetViaDiameter()/1e6 }, { "drill",nc->GetViaDrill()/1e6 },
                             { "color",utf(nc->GetPcbColor().ToHexString()).substr(0,7) } } );
    };
    pushClass(ns->GetDefaultNetclass());
    for( const auto& [name,nc] : ns->GetNetclasses() )
        if( nc && nc!=ns->GetDefaultNetclass() )
            pushClass(nc);
    data["classes"]=classes;
    const auto& colors=ns->GetNetColorAssignments();
    for( const auto& [name,net] : board->GetNetInfo().NetsByName() )
    {
        if( name.empty() || !net || net->GetNetCode()<=0 )
            continue;
        auto nc=ns->GetEffectiveNetClass(name);
        nets.push_back( { { "name",utf(name) }, { "group",utf(nc->GetName()) },
                          { "color",colors.count(name)?utf(colors.at(name).ToHexString()).substr(0,7):"" } } );
    }
    data["nets"]=nets;
    data["pins"]=Json::object();
    for( auto* fp : board->Footprints() )
        for( auto* pad : fp->Pads() )
            if( pad->GetNetCode()>0 && !pad->GetNumber().empty() )
                data["pins"][utf(fp->GetReference())][utf(pad->GetNumber())]=utf(pad->GetNetname());
    for( auto* area : board->Zones() )
        if( area->GetIsRuleArea() && !area->GetZoneName().empty() )
            areas.push_back( utf(area->GetZoneName()) );
    data["areas"]=areas;
    auto impedancePath=lixteen::pcb::ProjectImpedanceConfigPath(frame.Prj().GetProjectFullName().ToStdWstring());
    if(std::filesystem::is_regular_file(impedancePath))
    {
        auto z=Json::parse(read(impedancePath),nullptr,false);
        if(z.is_object()) data["impedance"]=z;
    }
    for( PCB_LAYER_ID id : board->GetEnabledLayers().CuStack() )
        data["layers"].push_back(utf(board->GetLayerName(id)));
    data["stack"]=stackData(board);
    size_t start=rules.find(beginMark);
    if( start!=Text::npos )
    {
        start+=sizeof(beginMark)-1;
        require( rules.substr(start,2)=="# " && rules.find(endMark,start)!=Text::npos,
                 "规则区块损坏，请先在高级设置中核对。" );
        data["saved"]=Json::parse(rules.substr(start+2,rules.find('\n',start)-start-2));
    }
    return data;
}

static void apply( PCB_EDIT_FRAME& frame, const Json& msg, const Text& original )
{
    BOARD* board=frame.GetBoard();
    auto& d=board->GetDesignSettings();
    const Path path=frame.GetDesignRulesPath().ToStdWstring();
    require( !frame.Prj().IsReadOnly(), "当前工程只读，无法应用规则。" );
    require( original==read(path), "规则已被其他窗口修改，请重新打开。" );
    DRC_SETUP_TRANSACTION tx(frame);
    auto ns=tx.nets;
    require( tx.files.Ready() && ns, "无法创建工程草稿。" );
    const auto& model=msg.at("model");
    Text body=original;
    auto start=body.find(beginMark);
    if( start!=Text::npos )
    {
        size_t end=body.find(endMark,start);
        require( end!=Text::npos, "旧规则区块不完整。" );
        body.erase(start,end+sizeof(endMark)-1-start);
    }
    if( body.find_first_not_of(" \t\r\n")==Text::npos )
        body="(version 1)\n";
    if( body.back()!='\n' )
        body+='\n';
    body+=Text(beginMark)+"# "+model.dump()+"\n"+msg.at("rules").get<Text>()+endMark;
    {
        std::vector<std::shared_ptr<DRC_RULE>> parsed;
        DRC_RULES_PARSER parser( wxs(body), wxS("ViaLeap") );
        parser.Parse(parsed,nullptr);
    }
    stage(path,body);
    if( msg.contains("impedance") )
    {
        auto zfile=lixteen::pcb::ProjectImpedanceConfigPath(frame.Prj().GetProjectFullName().ToStdWstring());
        auto raw=read(zfile);
        Json doc=raw.empty()?Json::object():Json::parse(raw);
        Json merged=Json::array();
        if(doc.contains("rules"))
        {
            require(doc.at("rules").is_array(),"原有阻抗规则格式不正确。");
            for(const auto& rule : doc.at("rules"))
                if(rule.value("id",Text()).rfind("ViaLeap:",0)!=0)
                    merged.push_back(rule);
        }
        for(const auto& rule : msg.at("impedance"))
        {
            for(const auto& old : merged)
                require(old.at("scope_kind")!=rule.at("scope_kind") || old.at("scope_name")!=rule.at("scope_name"),
                        "同一网络或网络类已有阻抗设置，请先核对已有规则。");
            merged.push_back(rule);
        }
        doc["rules"]=merged;
        doc["version"]=1;
        if(msg.contains("zTolerance")) doc["drc_tolerance_pct"]=msg.at("zTolerance");
        if(!doc.contains("drc_check_enabled")) doc["drc_check_enabled"]=true;
        stage(zfile,doc.dump(2));
    }
    if( msg.contains("xgroups") )
    {
        auto xfile=lixteen::pcb::XSignalsPathForBoardOrProject( frame.Prj().GetProjectFullName().ToStdWstring() );
        auto contents=read(xfile);
        Json doc=contents.empty()?Json::object():Json::parse(contents);
        auto& list=doc["groups"];
        if( list.is_null() )
            list=Json::array();
        require( list.is_array(), "已有 xSignal 文件格式不正确。" );
        auto keep=Json::array();
        for( const auto& x:list )
            if( !x.value("viaLeapRules",false) )
                keep.push_back(x);
        for( const auto& x:msg.at("xgroups") )
        {
            for( const auto& old:keep )
                require( old.at("name")!=x.at("name"), "等长组与已有高级组重名。" );
            keep.push_back(x);
        }
        list=keep;
        stage(xfile,doc.dump(2));
    }
    std::map<wxString,std::shared_ptr<NETCLASS>> classes;
    std::map<wxString,wxString> rename, moves;
    std::vector<std::function<void()>> update;
    auto colors=ns->GetNetColorAssignments();
    auto colorOf=[](const Json& c)
    {
        KIGFX::COLOR4D color;
        require( color.SetFromHexString(wxs(c)), "网络颜色无效。" );
        return color;
    };
    for( const auto& c:msg.at("classes") )
    {
        wxString name=wxs(c.at("name")), old=wxs(c.at("old"));
        bool def=name==NETCLASS::Default;
        require( !name.empty() && (def || !classes.count(name)), "网络类名称无效或重复。" );
        auto nc=def?ns->GetDefaultNetclass():tx.classes.count(old)?tx.classes.at(old):std::make_shared<NETCLASS>(name,false);
        if( !def )
        {
            classes.emplace(name,nc);
            if( !old.empty() )
                rename[old]=name;
            update.emplace_back([nc,name]{ nc->SetName(name); });
        }
        if( c.contains("color") )
            update.emplace_back([nc,color=colorOf(c.at("color"))]{ nc->SetPcbColor(color); });
        if( c.contains("width") )
            update.emplace_back([nc,v=iu(c.at("width"))]{ nc->SetTrackWidth(v); });
        if( c.contains("via") )
            update.emplace_back([nc,a=iu(c.at("via").at(0)),b=iu(c.at("via").at(1))]{
                nc->SetViaDiameter(a); nc->SetViaDrill(b);
            });
    }
    for( const auto& net:msg.at("nets") )
    {
        wxString name=wxs(net.at("name"));
        require( board->GetNetInfo().NetsByName().count(name), "工程网络已变化，请重新打开。" );
        if( net.contains("group") )
        {
            require( !ns->HasNetclassLabelAssignment(name), "原理图标签指定了网络类，请先核对标签。" );
            moves[name]=wxs(net.at("group"));
        }
        if( net.contains("color") )
        {
            if( net.at("color")=="" )
                colors.erase(name);
            else
                colors[name]=colorOf(net.at("color"));
        }
    }
    std::vector<std::pair<wxString,wxString>> patterns;
    for( const auto& [pattern,name]:tx.assignments )
    {
        if( moves.count(pattern) )
            continue;
        if( !tx.classes.count(name) || rename.count(name) )
            patterns.emplace_back(pattern,rename.count(name)?rename.at(name):name);
    }
    for( const auto& [net,name]:moves )
        if( name!=NETCLASS::Default )
            patterns.emplace_back(net,name);

    auto bound=limits(d);
    tx.dirty=true;
    for( const auto& change : msg.at("limits") )
        *bound.at(change.at(0).get<size_t>())=iu(change.at(1));
    if( msg.contains("stack") )
        setStack(board,msg.at("stack"));
    for(const auto& w : model.at("widths"))
    {
        int v=iu(w.at("w").at(1));
        auto& list=d.m_TrackWidthList;
        if(list.empty()) list.push_back(0);
        if(std::find(list.begin(),list.end(),v)==list.end()) list.push_back(v);
    }
    for(const auto& via : model.at("vias"))
    {
        const auto& size=via.at("size");
        VIA_DIMENSION v(iu(size.at(0)),iu(size.at(1)));
        auto& list=d.m_ViasDimensionsList;
        if(list.empty()) list.emplace_back(0,0);
        if(std::none_of(list.begin(),list.end(),[&](const auto& x){
            return v.m_Diameter==x.m_Diameter && v.m_Drill==x.m_Drill;
        })) list.push_back(v);
    }
    require( tx.files.Commit(), "规则文件提交失败，未应用修改。" );
    tx.committed=true;
    for( const auto& fn:update )
        fn();
    ns->SetNetclasses(classes);
    ns->ClearNetclassPatternAssignments();
    for( const auto& [pattern,name]:patterns )
        ns->SetNetclassPatternAssignment(pattern,name);
    ns->ClearNetColorAssignments();
    for( const auto& [net,color]:colors )
        ns->SetNetColorAssignment(net,color);
    auto* painter=static_cast<KIGFX::PCB_RENDER_SETTINGS*>(frame.GetCanvas()->GetView()->GetPainter()->GetSettings());
    auto& netColors=painter->GetNetColorMap();
    netColors.clear();
    for(const auto& [net,color]:colors)
        if(auto* item=board->GetNetInfo().GetNetItem(net))
            netColors[item->GetNetCode()]=color;
    ns->ClearAllCaches();
    board->SynchronizeNetsAndNetClasses(false);
    if( !frame.GetSettingsManager()->SaveProject(wxEmptyString,&frame.Prj()) )
        wxLogWarning(wxS("已应用规则，工程设置写入失败，请检查权限并另存工程。"));
    if( d.m_DRCEngine )
    {
        d.m_DRCEngine->SetBoard(board);
        d.m_DRCEngine->SetDesignSettings(&d);
        d.m_DRCEngine->InitEngine(wxFileName(frame.GetDesignRulesPath()));
        d.m_DRCEngine->ClearClearanceCache();
        d.m_DRCEngine->InitializeClearanceCache();
    }
}

// Only this fixed public catalog endpoint can be queried. No board bytes leave the process.
static Text downloadCatalog()
{
    Text result;
#ifdef __WXMSW__
    struct Handle
    {
        HINTERNET h;
        ~Handle(){ if(h) WinHttpCloseHandle(h); }
    };
    Handle session{WinHttpOpen(L"ViaLeap stackup",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,nullptr,nullptr,0)};
    if(!session.h) return {};
    WinHttpSetTimeouts(session.h,5000,6000,8000,14000);
    Handle conn{WinHttpConnect(session.h,L"cart.jlcpcb.com",INTERNET_DEFAULT_HTTPS_PORT,0)};
    if(!conn.h) return {};
    Handle request{WinHttpOpenRequest(conn.h,L"POST",L"/api/overseas-shop-cart/v1/shoppingCart/getImpedanceTemplateSettings",
                                      nullptr,nullptr,nullptr,WINHTTP_FLAG_SECURE)};
    DWORD compression=WINHTTP_DECOMPRESSION_FLAG_GZIP|WINHTTP_DECOMPRESSION_FLAG_DEFLATE;
    if(request.h) WinHttpSetOption(request.h,WINHTTP_OPTION_DECOMPRESSION,&compression,sizeof(compression));
    char query[]="{}";
    if(!request.h || !WinHttpSendRequest(request.h,L"Content-Type: application/json\r\nAccept: application/json\r\n",DWORD(-1),query,2,2,0)
        || !WinHttpReceiveResponse(request.h,nullptr)) return {};
    char buf[32768];
    DWORD len=0;
    while(WinHttpReadData(request.h,buf,sizeof(buf),&len) && len && result.size()<16777216)
        result.append(buf,len);
#elif defined( VL_RULES_HAS_CURL )
    CURL* curl = ::curl_easy_init();
    if( !curl ) return {};
    struct curl_slist* headers = nullptr;
    headers = ::curl_slist_append( headers, "Content-Type: application/json" );
    headers = ::curl_slist_append( headers, "Accept: application/json" );
    auto writeCb = +[]( char* ptr, size_t size, size_t nmemb, void* ud ) -> size_t {
        const size_t total = size * nmemb;
        auto* out = static_cast<Text*>( ud );
        if( !out || out->size() + total > 16777216 )
            return 0;
        out->append( ptr, total );
        return total;
    };
    ::curl_easy_setopt( curl, CURLOPT_URL,
                        "https://cart.jlcpcb.com/api/overseas-shop-cart/v1/shoppingCart/getImpedanceTemplateSettings" );
    ::curl_easy_setopt( curl, CURLOPT_USERAGENT, "ViaLeap stackup" );
    ::curl_easy_setopt( curl, CURLOPT_HTTPHEADER, headers );
    ::curl_easy_setopt( curl, CURLOPT_POST, 1L );
    ::curl_easy_setopt( curl, CURLOPT_POSTFIELDS, "{}" );
    ::curl_easy_setopt( curl, CURLOPT_POSTFIELDSIZE, 2L );
    ::curl_easy_setopt( curl, CURLOPT_ACCEPT_ENCODING, "" );
    ::curl_easy_setopt( curl, CURLOPT_WRITEFUNCTION, writeCb );
    ::curl_easy_setopt( curl, CURLOPT_WRITEDATA, &result );
    ::curl_easy_setopt( curl, CURLOPT_CONNECTTIMEOUT, 6L );
    ::curl_easy_setopt( curl, CURLOPT_TIMEOUT, 14L );
    ::curl_easy_setopt( curl, CURLOPT_NOSIGNAL, 1L );
    const CURLcode cc = ::curl_easy_perform( curl );
    ::curl_slist_free_all( headers );
    ::curl_easy_cleanup( curl );
    if( cc != CURLE_OK )
        return {};
#endif
    if( result.empty() )
        return {};
    auto reply=Json::parse(result,nullptr,false);
    if(!reply.is_discarded() && reply.is_object() && reply.contains("data") && reply["data"].is_array())
    {
        for(auto& row : reply["data"])
        {
            Json fields=Json::object();
            for(auto key : {"enableFlag","stencilLayer","stencilPly","cuprumThickness","insideCuprumThickness",
                            "templateName","compressionThickness","iaminationList","showName","defaultFlag","fixedFee","coefficient"})
                if(row.contains(key)) fields[key]=std::move(row[key]);
            row=std::move(fields);
        }
        reply["coverage"]="catalog";
        return reply.dump();
    }
    return {};
}

static int show( PCB_EDIT_FRAME& frame, wxWindow* parent, const wxString& initialPage )
{
#ifdef __WXMSW__
    const wxString backend = wxASCII_STR( wxWebViewBackendEdge );
#elif defined( __WXOSX__ )
    const wxString backend = wxASCII_STR( wxWebViewBackendWebKit );
#else
    const wxString backend = wxASCII_STR( wxWebViewBackendDefault );
#endif
    if( frame.Prj().IsNullProject() || !frame.Prj().GetProjectFile().NetSettings()
        || !wxWebView::IsBackendAvailable( backend ) )
        return wxID_MORE;
#ifdef __WXMSW__
    Path root=Path(wxStandardPaths::Get().GetExecutablePath().ToStdWstring()).parent_path().parent_path();
#else
    Path root=Path(wxStandardPaths::Get().GetExecutablePath().ToStdString(wxConvUTF8)).parent_path().parent_path();
#endif
    Path dir;
    for( const Path& cand : { root / "share" / "kicad" / "help" / "rules",
                              root / "SharedSupport" / "help" / "rules",
                              root / "Resources" / "help" / "rules" } )
    {
        std::error_code ec;
        if( std::filesystem::is_regular_file( cand / "index.html", ec ) && !ec )
        {
            dir = cand;
            break;
        }
    }
    if( dir.empty() )
        return wxID_MORE;
    Text html=read(dir/"index.html");
    if( html.empty() )
        return wxID_MORE;

    auto codePos=html.find("/*DESKTOP_JS*/");
    require( codePos!=Text::npos, "缺少规则适配器。" );
    html.replace(codePos,14,read(dir/"desktop.js"));
#ifdef __WXMSW__
    auto original=read(Path(frame.GetDesignRulesPath().ToStdWstring()));
#else
    auto original=read(Path(frame.GetDesignRulesPath().ToStdString(wxConvUTF8)));
#endif
    auto input=snapshot(frame,original);
    input["page"]=utf(initialPage);
    auto slot=html.find("/*BOARD_INPUT*/");
    require( slot!=Text::npos, "缺少桌面规则入口。" );
    Text encoded=input.dump(-1,' ',true);
    for( size_t pos=0; (pos=encoded.find('<',pos))!=Text::npos; pos+=6 )
        encoded.replace(pos,1,"\\u003c");
    html.replace(slot,15,encoded);
    wxDialog dialog(parent?parent:&frame,wxID_ANY,wxS("PCB 设计规则与板级设置"),
                    wxDefaultPosition,wxDefaultSize,wxDEFAULT_DIALOG_STYLE|wxRESIZE_BORDER|wxMAXIMIZE_BOX);
    auto* sizer=new wxBoxSizer(wxVERTICAL);
    auto* view=wxWebView::New(&dialog,wxID_ANY,"about:blank",wxDefaultPosition,wxDefaultSize,backend);
    if(!view)
    {
        delete sizer;
        return wxID_MORE;
    }
    sizer->Add(view,1,wxEXPAND);
    dialog.SetSizer(sizer);
    auto available=wxGetClientDisplayRect().GetSize();
    wxSize wanted=dialog.FromDIP(wxSize(1440,930));
    wanted.DecTo(available);
    dialog.SetSize(wanted);
    dialog.SetMinSize(dialog.FromDIP(wxSize(820,580)));
    dialog.CentreOnParent();
    LixteenApplyWindowChromeTheme(&dialog);
    LixteenApplyRecursiveDialogTheme(&dialog);
    view->EnableContextMenu(false);
    bool ready=false;
    wxTimer guard(&dialog);
    dialog.Bind(wxEVT_TIMER,[&](wxTimerEvent&){
        if(!ready && dialog.IsModal()) dialog.EndModal(wxID_MORE);
    });
    view->Bind(wxEVT_WEBVIEW_NAVIGATING,[](wxWebViewEvent& e){
        if(!e.GetURL().empty() && e.GetURL()!="about:blank") e.Veto();
    });
    view->Bind(wxEVT_WEBVIEW_NEWWINDOW,[](wxWebViewEvent& e){ e.Veto(); });
    view->Bind(wxEVT_WEBVIEW_SCRIPT_MESSAGE_RECEIVED,[&](wxWebViewEvent& e){
        auto m=Json::parse(utf(e.GetString()),nullptr,false);
        if(!m.is_object() || !dialog.IsModal()) return;
        auto action=m.value("action",Text());
        if(action=="ready"){ready=true;guard.Stop();return;}
        if(action=="cancel" || action=="advanced")
        {
            dialog.EndModal(action=="cancel"?wxID_CANCEL:wxID_MORE);
            return;
        }
        if(action=="catalog")
        {
            auto weak=std::make_shared<wxWeakRef<wxWebView>>(view);
            std::thread([weak]{
                Text data;
                try { data=downloadCatalog(); } catch(...) {}
                wxTheApp->CallAfter([weak,data=std::move(data)]{
                    if(auto* browser=weak->get())
                    {
                        const wxString payload=wxs(data);
                        browser->RunScriptAsync("window.vlCatalog=''");
                        for(size_t i=0; i<payload.length(); i+=180000)
                            browser->RunScriptAsync(wxs("window.vlCatalog+="+Json(utf(payload.Mid(i,180000))).dump()));
                        browser->RunScriptAsync("catalogDone(JSON.parse(window.vlCatalog || 'null'));delete window.vlCatalog");
                    }
                });
            }).detach();
            return;
        }
        if(action!="apply" || !ready) return;
        Text reason;
        try
        {
            apply(frame,m,original);
            dialog.EndModal(wxID_OK);
            return;
        }
        catch(const PARSE_ERROR&){reason="规则语法检查失败。请核对类名、网络和已有自定义规则。";}
        catch(const std::exception& err){reason=err.what();}
        catch(...){reason="未能应用规则，请核对工程文件。";}
        view->RunScriptAsync(wxs("saveFailed("+Json(reason).dump()+")"));
    });
#ifdef __WXMSW__
    view->Bind(wxEVT_WEBVIEW_CREATED,[&](wxWebViewEvent&){
        view->AddScriptMessageHandler("viaRules");
    });
    bool loaded=false;
    view->Bind(wxEVT_WEBVIEW_LOADED,[&](wxWebViewEvent&){
        if(loaded) return;
        loaded=true;
        view->RunScriptAsync(wxs("document.open();document.write("+Json(html).dump()+");document.close()"));
    });
#else
    view->AddScriptMessageHandler("viaRules");
    view->SetPage(wxs(html), "about:blank");
#endif
    guard.StartOnce(13000);
    return dialog.ShowModal();
}
} // namespace vl_rules

int ShowViaLeapBoardRules( PCB_EDIT_FRAME& frame, wxWindow* parent, const wxString& initial )
{
    try { return vl_rules::show(frame,parent,initial); }
    catch(...) { return wxID_MORE; }
}
