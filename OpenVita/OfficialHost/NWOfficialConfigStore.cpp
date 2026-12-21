// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWOfficialConfigStore.h"
#include "NWOfficialPaths.h"
#include <config/settings.h>
#include <yaml-cpp/yaml.h>
#include <pugixml.hpp>
#include <cctype>
#include <cmath>
#include <algorithm>
#include <cstdio>
#include <iterator>
#include <fstream>
#include <stdexcept>
#include <type_traits>
namespace nwvita::official {
namespace fs = std::filesystem;
namespace {
struct Field { const char *key; double initial, lo, hi; bool perGame, restart; };
const Field fields[] = {
#define SHARED(n,k,m,d,l,h,r) {k,d,l,h,true,r},
#define GLOBAL(n,k,m,d,l,h,r) {k,d,l,h,false,r},
    NW_CONFIG_SHARED(SHARED)
    NW_CONFIG_GLOBAL(GLOBAL)
    NW_CONFIG_IOS(GLOBAL)
    {"screen-filter",0,0,5,true,false}, {"ios-display-mode",0,0,2,true,false},
    NW_CONFIG_SHARED_V25(SHARED)
    NW_CONFIG_SHARED_V26(SHARED)
    NW_CONFIG_SHARED_V27(SHARED)
#undef SHARED
#undef GLOBAL
};
static_assert(std::size(fields)==NWConfigCount);
constexpr const char *screen_filters[]={"Bilinear","Nearest","Bicubic","FXAA","SMAA","FSR"};
int screen_filter_index(const std::string &filter) {
    for (int i=0;i<6;i++) if (filter==screen_filters[i]) return i;
    return 0;
}
void title_check(const std::string &title) {
    if (!title.empty() && !valid_title_id(title)) throw std::invalid_argument("Invalid installed title ID");
}
fs::path custom_path(const fs::path &root,const std::string &title) { return root/"config"/("config_"+title+".xml"); }
YAML::Node yaml(const fs::path &root) {
    if (!fs::exists(root/"config.yml")) return YAML::Node(YAML::NodeType::Map);
    auto node=YAML::LoadFile((root/"config.yml").string());
    if (!node.IsMap()) throw std::runtime_error("Invalid config.yml; existing file preserved");
    return node;
}
double numeric(const YAML::Node &node,const Field &f) {
    if (!node[f.key]) return f.initial;
    const auto s=node[f.key].as<std::string>();
    double v=s=="true"?1:s=="false"?0:node[f.key].as<double>();
    if (!std::isfinite(v)) throw std::runtime_error("Nonfinite config value");
    return std::clamp(v,f.lo,f.hi);
}
template<class T> void load_known(T &out,const YAML::Node &node,const char *key) {
    if constexpr (!std::is_enum_v<T>) { if (node[key]) out=node[key].as<T>(); }
}
void atomic_yaml(const fs::path &root,const YAML::Node &node) {
    fs::create_directories(root);
    const auto temp=root/"config.yml.ios-pending";
    std::ofstream out(temp,std::ios::trunc);
    if (!out) throw std::runtime_error("Cannot write configuration");
    out<<node;out<<'\n';out.close();
    if (!out) throw std::runtime_error("Configuration write failed");
    fs::rename(temp,root/"config.yml");
}
constexpr const char *dialog_language_marker="ios-dialog-lang-follows-system";
void migrate_dialog_language(const fs::path &root) {
    if (!fs::exists(root/"config.yml")) return;
    auto node=yaml(root);
    if (node[dialog_language_marker]) return;
    if (node["dialog-lang"] && node["dialog-lang"].as<std::string>()=="1") node["dialog-lang"]=-1;
    std::error_code ec;
    for (const auto &entry : fs::directory_iterator(root/"config",ec)) {
        const auto name=entry.path().filename().string();
        if (!name.starts_with("config_") || entry.path().extension()!=".xml") continue;
        pugi::xml_document doc;
        if (!doc.load_file(entry.path().c_str())) continue;
        auto lang=doc.child("config").child("system").attribute("dialog-lang");
        if (lang && lang.as_int(-1)==1) {
            lang.set_value(-1);
            const auto temp=entry.path().string()+".ios-pending";
            if (!doc.save_file(temp.c_str())) throw std::runtime_error("Cannot write per-game configuration");
            fs::rename(temp,entry.path());
        }
    }
    node[dialog_language_marker]=true;
    atomic_yaml(root,node);
}
void valid_custom(const fs::path &root,const std::string &title) {
    if (title.empty() || !fs::exists(custom_path(root,title))) return;
    pugi::xml_document doc;
    if (!doc.load_file(custom_path(root,title).c_str()) || !doc.child("config"))
        throw std::runtime_error("Invalid per-game configuration; existing file preserved");
}
void set_current(Config::CurrentConfig &c,NWOfficialConfigKey key,double value) {
    switch(key) {
#define SET(n,k,m,d,l,h,r) case NWConfig##n: c.m=static_cast<decltype(c.m)>(value);break;
    NW_CONFIG_SHARED(SET)
    NW_CONFIG_SHARED_V25(SET)
    NW_CONFIG_SHARED_V26(SET)
    NW_CONFIG_SHARED_V27(SET)
#undef SET
    case NWConfigScreenFilter:c.screen_filter=screen_filters[static_cast<int>(value)];break;
    case NWConfigDisplayMode:c.stretch_the_display_area=value==1;c.fullscreen_hd_res_pixel_perfect=value==2;break;
    default:throw std::invalid_argument("Setting has no per-game support");
    }
}
void current_values(NWOfficialConfigValues &out,const Config::CurrentConfig &c) {
#define GET(n,k,m,d,l,h,r) out.values[NWConfig##n]=c.m;
    NW_CONFIG_SHARED(GET)
    NW_CONFIG_SHARED_V25(GET)
    NW_CONFIG_SHARED_V26(GET)
    NW_CONFIG_SHARED_V27(GET)
#undef GET
    out.values[NWConfigScreenFilter]=screen_filter_index(c.screen_filter);
    out.values[NWConfigDisplayMode]=c.fullscreen_hd_res_pixel_perfect?2:c.stretch_the_display_area?1:0;
    snprintf(out.memory_mapping,sizeof(out.memory_mapping),"%s",c.memory_mapping.c_str());
}
}
void ConfigStore::load(Config &out,const std::string &title) const {
    title_check(title);migrate_dialog_language(root);auto node=yaml(root);
#define KNOWN(t,k,d,m) load_known(out.m,node,k);
    CONFIG_LIST(KNOWN)
#undef KNOWN
#define LOAD(n,k,m,d,l,h,r) out.m=static_cast<decltype(out.m)>(numeric(node,fields[NWConfig##n]));
    NW_CONFIG_SHARED(LOAD)
    NW_CONFIG_SHARED_V25(LOAD)
    NW_CONFIG_SHARED_V26(LOAD)
    NW_CONFIG_SHARED_V27(LOAD)
    NW_CONFIG_GLOBAL(LOAD)
#undef LOAD
    out.screen_filter=node["screen-filter"]?node["screen-filter"].as<std::string>():"Bilinear";
    out.screen_filter=screen_filters[screen_filter_index(out.screen_filter)];
    out.stretch_the_display_area=node["stretch_the_display_area"]?node["stretch_the_display_area"].as<bool>():false;
    out.fullscreen_hd_res_pixel_perfect=node["fullscreen_hd_res_pixel_perfect"]?node["fullscreen_hd_res_pixel_perfect"].as<bool>():false;
    out.memory_mapping=node["memory-mapping"]?node["memory-mapping"].as<std::string>():"double-buffer";
    out.validation_layer=false;out.gdbstub=false;out.shader_cache=true;
    valid_custom(root,title);
    config::set_current_config(out,root,title);
    static const char *const sync_pipeline_titles[] = {
#include "NWOfficialTitleDefaults.inc"
    };
    if (std::find(std::begin(sync_pipeline_titles), std::end(sync_pipeline_titles), title) != std::end(sync_pipeline_titles) &&
        !fs::exists(custom_path(root,title)))
        out.current_config.async_pipeline_compilation = false;
    out.current_config.validation_layer=false;
    out.current_config.shader_cache=true;
    out.current_config.backend_renderer="Vulkan";
#define CLAMP(n,k,m,d,l,h,r) out.current_config.m=static_cast<decltype(out.current_config.m)>(std::clamp(double(out.current_config.m),double(l),double(h)));
    NW_CONFIG_SHARED(CLAMP)
    NW_CONFIG_SHARED_V25(CLAMP)
    NW_CONFIG_SHARED_V26(CLAMP)
    NW_CONFIG_SHARED_V27(CLAMP)
#undef CLAMP
}
NWOfficialConfigValues ConfigStore::get(const std::string &title) const {
    Config cfg;load(cfg,title);auto node=yaml(root);
    NWOfficialConfigValues out{};out.struct_size=sizeof(out);
    out.has_game_override=!title.empty() && config::has_custom_config(root,title);
    for (unsigned i=0;i<NWConfigCount;i++)
        if (i!=NWConfigScreenFilter && i!=NWConfigDisplayMode) out.values[i]=numeric(node,fields[i]);
    current_values(out,cfg.current_config);return out;
}
void ConfigStore::set(const std::string &title,NWOfficialConfigKey key,double value) {
    title_check(title);migrate_dialog_language(root);
    if (key<0 || key>=NWConfigCount || !std::isfinite(value)) throw std::invalid_argument("Invalid setting");
    const auto &f=fields[key];
    if (value<f.lo || value>f.hi) throw std::invalid_argument("Setting outside supported range");
    if (key!=NWConfigDeadzone && key!=NWConfigControlsOpacity && key!=NWConfigControlsSize && key!=NWConfigAnalogMultiplier && std::floor(value)!=value)
        throw std::invalid_argument("Integer setting required");
    if (key==NWConfigAnisotropy && value!=1 && value!=2 && value!=4 && value!=8 && value!=16)
        throw std::invalid_argument("Unsupported anisotropic filtering");
    if (!title.empty()) {
        if (!f.perGame) throw std::invalid_argument("Global setting only");
        Config cfg;load(cfg,title);set_current(cfg.current_config,key,value);
        const auto staging=root/"ios-pending-profile";
        fs::create_directories(staging);
        if (!config::save_custom_config(cfg.current_config,staging,title)) throw std::runtime_error("Cannot write per-game configuration");
        fs::create_directories(root/"config");
        fs::rename(custom_path(staging,title),custom_path(root,title));
    } else {
        auto node=yaml(root);
        if (key==NWConfigScreenFilter) node["screen-filter"]=screen_filters[static_cast<int>(value)];
        else if (key==NWConfigDisplayMode) {
            node["stretch_the_display_area"]=value==1;
            node["fullscreen_hd_res_pixel_perfect"]=value==2;
        } else {
            switch(key) {
#define YAML_SET(n,k,m,d,l,h,r) case NWConfig##n: node[k]=static_cast<decltype(Config{}.m)>(value);break;
                NW_CONFIG_SHARED(YAML_SET)
                NW_CONFIG_SHARED_V25(YAML_SET)
                NW_CONFIG_SHARED_V26(YAML_SET)
                NW_CONFIG_SHARED_V27(YAML_SET)
                NW_CONFIG_GLOBAL(YAML_SET)
#undef YAML_SET
                default:node[f.key]=value;break;
            }
        }
        node["validation-layer"]=false;
        atomic_yaml(root,node);
    }
}
void ConfigStore::reset_game(const std::string &title) {
    if (title.empty()) throw std::invalid_argument("A game ID is required");
    title_check(title);fs::remove(custom_path(root,title));
}
namespace {
enum class Region { Unknown, Japan, America, Europe, Asia, Korea };
std::string upper_prefix(const std::string &text,size_t length) {
    std::string out=text.substr(0,std::min(length,text.size()));
    for (auto &c : out) c=static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return out;
}
Region title_region(const std::string &title_id,const std::string &content_id) {
    const auto content=upper_prefix(content_id,2);
    if (content=="KP") return Region::Korea;
    static const std::pair<const char *,Region> titles[]={
        {"PCSC",Region::Japan},{"PCSG",Region::Japan},{"PCSH",Region::Japan},{"VCJS",Region::Japan},
        {"VLJM",Region::Japan},{"VLJS",Region::Japan},{"PCSD",Region::Asia},{"VCAS",Region::Asia},
        {"VLAS",Region::Asia},{"PCSA",Region::America},{"PCSE",Region::America},{"PCSB",Region::Europe},
        {"PCSF",Region::Europe}};
    const auto prefix=upper_prefix(title_id,4);
    for (const auto &[name,region] : titles) if (prefix==name) return region;
    static const std::pair<const char *,Region> contents[]={
        {"JP",Region::Japan},{"UP",Region::America},{"EP",Region::Europe},{"HP",Region::Asia}};
    for (const auto &[name,region] : contents) if (content==name) return region;
    return Region::Unknown;
}
}
int region_language(const std::string &title_id,const std::string &content_id,int configured) {
    const auto offered=[configured](std::initializer_list<SceSystemParamLang> list) {
        return std::find(list.begin(),list.end(),static_cast<SceSystemParamLang>(configured))!=list.end();
    };
    switch (title_region(title_id,content_id)) {
    case Region::Japan: return SCE_SYSTEM_PARAM_LANG_JAPANESE;
    case Region::Korea: return SCE_SYSTEM_PARAM_LANG_KOREAN;
    case Region::Asia:
        return offered({SCE_SYSTEM_PARAM_LANG_CHINESE_T,SCE_SYSTEM_PARAM_LANG_CHINESE_S})?configured:SCE_SYSTEM_PARAM_LANG_CHINESE_T;
    case Region::America:
        return offered({SCE_SYSTEM_PARAM_LANG_ENGLISH_US,SCE_SYSTEM_PARAM_LANG_FRENCH,SCE_SYSTEM_PARAM_LANG_SPANISH,
                        SCE_SYSTEM_PARAM_LANG_PORTUGUESE_BR})?configured:SCE_SYSTEM_PARAM_LANG_ENGLISH_US;
    case Region::Europe:
        return offered({SCE_SYSTEM_PARAM_LANG_ENGLISH_GB,SCE_SYSTEM_PARAM_LANG_FRENCH,SCE_SYSTEM_PARAM_LANG_SPANISH,
                        SCE_SYSTEM_PARAM_LANG_GERMAN,SCE_SYSTEM_PARAM_LANG_ITALIAN,SCE_SYSTEM_PARAM_LANG_DUTCH,
                        SCE_SYSTEM_PARAM_LANG_PORTUGUESE_PT,SCE_SYSTEM_PARAM_LANG_RUSSIAN,SCE_SYSTEM_PARAM_LANG_FINNISH,
                        SCE_SYSTEM_PARAM_LANG_SWEDISH,SCE_SYSTEM_PARAM_LANG_DANISH,SCE_SYSTEM_PARAM_LANG_NORWEGIAN,
                        SCE_SYSTEM_PARAM_LANG_POLISH,SCE_SYSTEM_PARAM_LANG_TURKISH})?configured:SCE_SYSTEM_PARAM_LANG_ENGLISH_GB;
    case Region::Unknown: break;
    }
    return -1;
}
bool apply_region_language(Config::CurrentConfig &c,const std::string &title_id,const std::string &content_id) {
    if (!c.language_from_region) return false;
    const int language=region_language(title_id,content_id,c.sys_lang);
    if (language<0) return false;
    c.sys_lang=language;
    c.dialog_lang=-1;
    return true;
}
}
extern "C" int NWOfficialConfigSupportsGame(NWOfficialConfigKey key) {
    return key>=0 && key<NWConfigCount && nwvita::official::fields[key].perGame;
}
extern "C" int NWOfficialConfigNeedsRestart(NWOfficialConfigKey key) {
    return key>=0 && key<NWConfigCount && nwvita::official::fields[key].restart;
}
