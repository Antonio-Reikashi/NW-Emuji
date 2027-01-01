// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-2.0-or-later
#import "NWPSPNativeSettings.h"
#include "NWPSPPresentationPolicy.h"
#include "UI/GameSettingsScreen.h"
#include "UI/SettingsPage.h"
#include "Common/UI/ScreenManager.h"
#include "Common/UI/PopupScreens.h"
#include "Common/UI/ViewGroup.h"
#include "Common/System/System.h"
#include "Common/System/Request.h"
#include "Core/Config.h"
#include "Core/ConfigSettings.h"
#include "Core/System.h"
#include "Core/Instance.h"
#include "Common/Data/Format/IniFile.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <stdexcept>

static NSURL *NWPSPReportFile(NSString *name){
    NSURL *support=[NSFileManager.defaultManager URLsForDirectory:NSApplicationSupportDirectory inDomains:NSUserDomainMask].firstObject;
    NSURL *folder=[support URLByAppendingPathComponent:@"Diagnostics" isDirectory:YES];
    [NSFileManager.defaultManager createDirectoryAtURL:folder withIntermediateDirectories:YES attributes:nil error:nil];
    return [folder URLByAppendingPathComponent:name];
}

extern ScreenManager *g_screenManager;
namespace {
NSString *NS(std::string_view s) {
    return [[NSString alloc] initWithBytes:s.data() length:s.size() encoding:NSUTF8StringEncoding] ?: @"";
}
std::string ST(NSString *s) { return s.UTF8String ?: ""; }
void RecordNativeConfigState(NSString *stage, std::optional<bool> saveResult=std::nullopt) {
    static NSMutableArray *events=[NSMutableArray new];
    IniFile ini; bool diskSound=false; bool diskHasSound=false;
    const bool exists=ini.Load(g_Config.IniFilename());
    if(exists)if(const auto *sound=ini.GetSection("Sound"))diskHasSound=sound->Get("Enable",&diskSound);
    NSMutableDictionary *entry=[@{@"stage":stage,@"instanceID":@(PPSSPP_ID),@"firstInstance":@(IsFirstInstance()),
        @"saveSettings":@(g_Config.bSaveSettings),@"gameSpecific":@(g_Config.IsGameSpecific()),
        @"iniPath":NS(g_Config.IniFilename().ToString()),@"memoryStickPath":NS(g_Config.memStickDirectory.ToString()),
        @"systemDirectory":NS(GetSysDirectory(DIRECTORY_SYSTEM).ToString()),@"iniExists":@(exists),
        @"runtimeEnableSound":@(g_Config.bEnableSound),@"diskEnableSound":diskHasSound?@(diskSound):NSNull.null} mutableCopy];
    if(saveResult)entry[@"nativeSaveReturnedTrue"]=@(*saveResult);
    [events addObject:entry];if(events.count>128)[events removeObjectAtIndex:0];
    [[NSJSONSerialization dataWithJSONObject:events options:NSJSONWritingPrettyPrinted error:nil]
        writeToURL:NWPSPReportFile(@"PSPNativeSettingsState.json") atomically:YES];
}
struct Route { std::string tag, title; I18NCat cat; std::function<void(SettingsPage *)> build; std::vector<std::string> links; };
class NativeSettingsScreenHost : public GameSettingsScreen {
public:
    NativeSettingsScreenHost(const Path &path, std::function<void()> destroyed, dispatch_block_t closed)
        : GameSettingsScreen(path), destroyed_(std::move(destroyed)), closed_([closed copy]) {}
    ~NativeSettingsScreenHost() override {
        if (destroyed_) destroyed_();
        NWPSPSettingsPresentation(false);
        System_PostUIMessage(UIMessage::RECREATE_VIEWS);
        if (closed_) dispatch_async(dispatch_get_main_queue(), closed_);
    }
private:
    std::function<void()> destroyed_;
    dispatch_block_t closed_;
};
class NativeSettingsPageHost : public SettingsPageHost {
public:
    explicit NativeSettingsPageHost(NativeSettingsScreenHost *screen):screen_(screen) {}
    ~NativeSettingsPageHost() override { ForgetRequests(); }
    void ForgetRequests() {
        if(token_>=0){g_requestManager.ForgetRequestsWithToken(token_);token_=-1;}
    }
    ScreenManager *PageScreenManager() override {return screen_->PageScreenManager();}
    int PageRequesterToken() override {
        if(token_<0)token_=g_requestManager.GenerateRequesterToken();
        return token_;
    }
    void RecreatePageViews() override {screen_->RecreatePageViews();}
    const Path &PageGamePath() const override {return screen_->PageGamePath();}
    void RestartOrDo(std::function<void()> otherwise) override {
        static_cast<SettingsPageHost *>(screen_)->RestartOrDo(std::move(otherwise));
    }
private:
    NativeSettingsScreenHost *screen_;
    int token_=-1;
};
struct Session {
    NativeSettingsScreenHost *screen = nullptr;
    std::map<std::string, Route> routes;
    std::unique_ptr<NativeSettingsPageHost> host;
    std::unique_ptr<SettingsPage> page;
    std::unique_ptr<UI::LinearLayout> views;
    std::vector<UI::View *> items;
    std::vector<int> nativePath;
    std::string current;
    uint64_t generation = 0;
    bool closed = false;
    bool contractTestRan = false;
    ~Session() {
        if(host)host->ForgetRequests();
        views.reset();page.reset();
    }
};
std::shared_ptr<Session> active;

void Build(Session &s, const std::string &id) {
    const auto found = s.routes.find(id);
    if (found == s.routes.end()) throw std::runtime_error("Pagina non disponibile. Riapri l’elenco aggiornato.");
    Route route = found->second;
    s.host->ForgetRequests();
    auto page = std::make_unique<SettingsPage>(route.cat, s.host.get());
    route.build(page.get());
    s.nativePath.clear();
    for (const auto &key : route.links) {
        const auto &entries = page->Items();
        auto link = std::find_if(entries.begin(), entries.end(), [&](const SettingItem &i) {
            return i.type == SettingType::Link && i.text.key && key == i.text.key && i.visible;
        });
        if (link == entries.end()) throw std::runtime_error("Questa pagina è cambiata. Torna alla pagina precedente.");
        s.nativePath.push_back((int)std::distance(entries.begin(), link));
        auto next = std::make_unique<SettingsPage>(link->linkCat, s.host.get());
        link->linkBuild(next.get());
        page = std::move(next);
    }
    auto views = std::make_unique<UI::LinearLayout>(ORIENT_VERTICAL);
    std::vector<UI::View *> items;
    CreateSettingViews(*page, views.get(), g_screenManager, &items);
    for (auto *view : items)
        if (auto *choice = dynamic_cast<UI::PopupMultiChoice *>(view)) choice->PrepareNativeChoices();
    s.views.reset();
    s.page = std::move(page); s.views = std::move(views); s.items = std::move(items);
    s.current = id; ++s.generation;
}

NSDictionary *Snapshot(Session &s) {
    NSMutableArray *pages = [NSMutableArray new];
    s.screen->VisitNativeSettingsPages([&](const char *tag, std::string_view title, const char *, const char *, I18NCat cat, std::function<void(SettingsPage *)> build) {
        auto it = s.routes.find(tag);
        if (it == s.routes.end()) s.routes[tag] = Route{tag, std::string(title), cat, build, {}};
        [pages addObject:@{@"id":@(tag), @"title":NS(title)}];
    });
    NSMutableArray *rows = [NSMutableArray new];
    if (s.page) {
        const auto cat = s.page->DefaultCat();
        size_t index = 0;
        for (const auto &item : s.page->Items()) {
            auto *view = index < s.items.size() ? s.items[index] : nullptr;
            NSMutableDictionary *row = [@{@"index":@(index), @"id":[NSString stringWithFormat:@"%llu:%zu",(unsigned long long)s.generation,index],
                @"title":NS(item.text.Translate(cat)), @"hint":NS(item.hint.Translate(cat)),
                @"type":@((int)item.type), @"key":@(item.text.key ?: ""), @"enabled":@(view && view->IsEnabled()),
                @"visible":@(item.visible && view && view->GetVisibility()!=UI::V_GONE),
                @"reason":view ? NS(view->GetDisabledReason()) : @"", @"native":@NO} mutableCopy];
            if(view && !view->IsEnabled() && [row[@"reason"] length]==0) {
                bool requiresOff=false;
                const bool *dependency=view->GetEnabledPtr(&requiresOff);
                const auto *reference=dependency?Config::FindSetting(dependency):nullptr;
                if(reference && reference->setting->Info().label) {
                    const auto &info=reference->setting->Info();
                    NSString *label=NS(T(info.cat,info.label,info.labelDefault?info.labelDefault:""));
                    row[@"reason"]=[NSString stringWithFormat:@"Richiede «%@» %@.",label,requiresOff?@"disattivata":@"attivata"];
                } else row[@"reason"]=@"Non disponibile con le funzionalità o lo stato corrente di PPSSPP su questo dispositivo.";
            }
            if (!NWPSPReadPresentation().native && (cat==I18NCat::CONTROLS || (item.text.key && std::string(item.text.key)=="Display layout & effects")))
                row[@"hostNotice"]=@"Con la disposizione Wayfinder i comandi touch e l’area dello schermo sono gestiti dal player. Questi valori restano salvati per Disposizione nativa PPSSPP; l’anteprima nativa li mostra senza override.";
            switch (item.type) {
            case SettingType::Bool:
                row[@"value"] = @(item.getBool ? item.getBool() : item.ptr && *(bool *)item.ptr); break;
            case SettingType::IntChoice: {
                row[@"value"] = @(*(int *)item.ptr);
                NSMutableArray *choices = [NSMutableArray new];
                auto *choice = dynamic_cast<UI::PopupMultiChoice *>(view);
                for (int i = 0; i < item.numChoices; ++i) {
                    if (choice && choice->IsChoiceHidden(i)) continue;
                    NSString *title = choice ? NS(choice->NativeChoiceText(i)) : NS(item.choices[i]);
                    [choices addObject:@{@"value":@(i+item.minVal),@"title":title}];
                }
                row[@"choices"]=choices; break;
            }
            case SettingType::StringChoice: {
                row[@"value"] = NS(*(std::string *)item.ptr);
                NSMutableArray *choices = [NSMutableArray new];
                for (size_t i=0;i<item.choiceNames.size();++i)
                    [choices addObject:@{@"title":NS(item.choiceNames[i]), @"value":NS(item.choiceValues.empty()?item.choiceNames[i]:item.choiceValues[i])}];
                row[@"choices"] = choices; break;
            }
            case SettingType::IntSlider: {
                if (item.liveUpdate) row[@"native"]=@YES;
                row[@"value"]=@(*(int *)item.ptr); row[@"min"]=@(item.minValue); row[@"max"]=@(item.maxValue); row[@"step"]=@(std::max(1,item.step));
                row[@"default"]=@(item.hasDefault ? item.defaultValue : Config::GetDefaultValueInt((int *)item.ptr));
                NSMutableArray *allowed=[NSMutableArray new];
                for(size_t i=0;i<item.restrictCount;++i) [allowed addObject:@(item.restrictTo[i])];
                row[@"allowed"]=allowed; row[@"units"]=NS(item.units); row[@"zero"]=NS(item.zeroLabel.Translate(cat)); row[@"negative"]=NS(item.negativeLabel.Translate(cat)); break;
            }
            case SettingType::FloatSlider:
                if (item.liveUpdate || item.fStep<=0) row[@"native"]=@YES;
                row[@"value"]=@(*(float *)item.ptr); row[@"min"]=@(item.fMinValue); row[@"max"]=@(item.fMaxValue); row[@"step"]=@(item.fStep);
                row[@"default"]=@(item.fDefaultValue); row[@"units"]=NS(item.units); break;
            case SettingType::Info: row[@"detail"]=NS(item.rightText); break;
            case SettingType::Choice: case SettingType::Custom: row[@"native"]=@YES; break;
            case SettingType::Link: {
                if (s.routes[s.current].links.size() >= 8) { row[@"native"]=@YES; break; }
                Route next=s.routes[s.current];
                std::string key=item.text.key ?: "";
                next.links.push_back(key); next.title=ST(row[@"title"]);
                std::string id=s.current+"/"+std::to_string(key.size())+":"+key;
                s.routes[id]=std::move(next); row[@"page"]=NS(id); break;
            }
            default: break;
            }
            if (view && item.type==SettingType::Custom && [row[@"title"] length]==0) row[@"title"]=NS(view->DescribeText());
            [rows addObject:row]; ++index;
        }
    }
    return @{@"pages":pages,@"rows":rows,@"page":NS(s.current),@"generation":@(s.generation),
             @"title":s.current.empty()?@"Impostazioni PSP":NS(s.routes[s.current].title),
             @"scope":g_Config.IsGameSpecific()?@"Configurazione della partita":@"Configurazione PSP globale"};
}

bool Mutate(Session &s, const SettingItem &item, UI::View *view, id value, NSString **error) {
    if (!view || !view->IsEnabled() || view->GetVisibility()==UI::V_GONE) { *error=@"Questa opzione non è disponibile nello stato attuale."; return false; }
    UI::EventParams event{}; event.v=view;
    if (item.type!=SettingType::StringChoice && ![value isKindOfClass:NSNumber.class]) { *error=@"Valore numerico non valido."; return false; }
    if (item.type==SettingType::Bool) {
        if ([value doubleValue]!=0 && [value doubleValue]!=1) { *error=@"Valore booleano non valido."; return false; }
        auto *box=dynamic_cast<UI::CheckBox *>(view);
        if (!box) { *error=@"Controllo nativo non valido."; return false; }
        if(item.ptr==&g_Config.bEnableSound)RecordNativeConfigState(@"audio-before-mutation");
        if (box->Toggled()!=[value boolValue]) box->Toggle();
        box->OnClick.Dispatch(event);
        if(item.ptr==&g_Config.bEnableSound)RecordNativeConfigState(@"audio-after-native-OnClick");
        return true;
    }
    if (item.type==SettingType::StringChoice) {
        if (![value isKindOfClass:NSString.class]) { *error=@"Valore testuale non valido."; return false; }
        auto v=ST([value description]);
        const auto &values=item.choiceValues.empty()?item.choiceNames:item.choiceValues;
        auto found=std::find(values.begin(),values.end(),v);
        if (found==values.end()) { *error=@"Scelta non disponibile."; return false; }
        *(std::string *)item.ptr=v; event.a=(uint32_t)std::distance(values.begin(),found); event.b=1; event.s=v;
        dynamic_cast<UI::PopupMultiChoice *>(view)->OnChoice.Dispatch(event); return true;
    }
    const double number=[value doubleValue];
    if (!std::isfinite(number)) { *error=@"Valore non valido."; return false; }
    if (item.type==SettingType::IntChoice) {
        auto *choice=dynamic_cast<UI::PopupMultiChoice *>(view);
        if (number!=std::trunc(number) || number<item.minVal || number>=double(item.minVal)+item.numChoices || !choice || choice->IsChoiceHidden((int)number-item.minVal)) { *error=@"Scelta non disponibile su questo dispositivo."; return false; }
        *(int *)item.ptr=(int)number; event.a=(int)number-item.minVal; event.b=1; choice->OnChoice.Dispatch(event); return true;
    }
    if (item.type==SettingType::IntSlider) {
        bool allowed=number==std::trunc(number) && number>=item.minValue && number<=item.maxValue;
        if (item.restrictCount) allowed=allowed && std::find(item.restrictTo,item.restrictTo+item.restrictCount,(int)number)!=item.restrictTo+item.restrictCount;
        if (!allowed) { *error=@"Valore fuori dall’intervallo nativo."; return false; }
        *(int *)item.ptr=(int)number; event.a=(int)number; event.f=number;
        dynamic_cast<UI::PopupSliderChoice *>(view)->OnChange.Dispatch(event); return true;
    }
    if (item.type==SettingType::FloatSlider) {
        if (number<item.fMinValue || number>item.fMaxValue) { *error=@"Valore fuori dall’intervallo nativo."; return false; }
        *(float *)item.ptr=(float)number; event.f=(float)number;
        dynamic_cast<UI::PopupSliderChoiceFloat *>(view)->OnChange.Dispatch(event); return true;
    }
    *error=@"Questa azione richiede il pannello nativo."; return false;
}

size_t ResolveItem(const Session &s, NSDictionary *values) {
    if ([values[@"generation"] unsignedLongLongValue]!=s.generation || ST(values[@"page"])!=s.current)
        throw std::runtime_error("La pagina è cambiata. Riprova dall’elenco aggiornato.");
    if (![values[@"index"] isKindOfClass:NSNumber.class]) throw std::runtime_error("Opzione non valida.");
    const auto index=[values[@"index"] unsignedIntegerValue];
    if (!s.page || index>=s.page->Items().size() || index>=s.items.size()) throw std::runtime_error("Opzione non disponibile.");
    return index;
}

void ContractTests(Session &s) {
    const auto restorePage=s.current;
    NSMutableArray *checks=[NSMutableArray new];
    auto require=[&](bool pass,NSString *name) {
        [checks addObject:@{@"test":name,@"passed":@(pass)}];
    };
    size_t described=0, visible=0;
    std::vector<std::string> visited;
    for(size_t pass=0;pass<128;++pass) {
        auto next=std::find_if(s.routes.begin(),s.routes.end(),[&](const auto &p){return std::find(visited.begin(),visited.end(),p.first)==visited.end();});
        if(next==s.routes.end())break;
        const auto id=next->first;visited.push_back(id);Build(s,id);
        NSDictionary *snapshot=Snapshot(s);NSArray *rows=snapshot[@"rows"];
        require(rows.count==s.page->Items().size(),@"Every native item has a schema entry");
        for(size_t i=0;i<s.items.size();++i) {
            NSDictionary *row=rows[i];const auto &item=s.page->Items()[i];auto *view=s.items[i];
            const bool shown=item.visible && view && view->GetVisibility()!=UI::V_GONE;
            require([row[@"visible"] boolValue]==shown,@"Visibility matches the native widget including null custom controls");
            if(shown)++visible;
            require([row[@"enabled"] boolValue]==(view && view->IsEnabled()),@"Enabled state matches native widget capabilities");
            ++described;
        }
    }
    require(visited.size()==s.routes.size(),@"Native page graph covered within explicit 128-page audit bound");
    Build(s,"GameSettingsAudio");
    const auto &items=s.page->Items();
    auto boolean=std::find_if(items.begin(),items.end(),[](const SettingItem &i){return i.ptr==&g_Config.bEnableSound;});
    require(boolean!=items.end(),@"Native audio Bool exists");
    if(boolean!=items.end()) {
        const auto index=(size_t)std::distance(items.begin(),boolean);const bool original=g_Config.bEnableSound;
        NSString *error=nil;bool accepted=Mutate(s,*boolean,s.items[index],@(!original),&error);
        require(accepted && !error && g_Config.bEnableSound==!original,@"Bool changes once after the real native OnClick");
        error=nil;accepted=Mutate(s,*boolean,s.items[index],@(original),&error);
        require(accepted && !error && g_Config.bEnableSound==original,@"Bool restores once after the real native OnClick");
    }
    auto found=std::find_if(items.begin(),items.end(),[](const SettingItem &i){return i.ptr==&g_Config.iGameVolume;});
    require(found!=items.end(),@"Native audio volume exists");
    if(found!=items.end()) {
        const auto index=(size_t)std::distance(items.begin(),found);const auto &item=*found;
        auto *view=s.items[index];const int original=g_Config.iGameVolume;
        for(id value in @[@((double)item.minValue-1),@((double)item.maxValue+1),@(NAN),@"invalid",NSNull.null]) {
            NSString *error=nil;const bool accepted=Mutate(s,item,view,value,&error);
            require(!accepted && error && g_Config.iGameVolume==original,@"Invalid volume rejected atomically");
        }
        if(view && view->IsEnabled()) {
            const int chosen=original<item.maxValue?original+1:original-1;
            NSString *error=nil;bool accepted=Mutate(s,item,view,@(chosen),&error);
            require(accepted && !error && g_Config.iGameVolume==chosen,@"Valid volume reaches native Config through native event");
            error=nil;accepted=Mutate(s,item,view,@(original),&error);
            require(accepted && !error && g_Config.iGameVolume==original,@"Original volume restored through native event");
        }
        NSDictionary *stale=@{@"page":NS(s.current),@"generation":@(s.generation),@"index":@(index)};
        Build(s,s.current);bool rejected=false;
        try { ResolveItem(s,stale); } catch(const std::exception &) { rejected=true; }
        require(rejected && g_Config.iGameVolume==original,@"Stale snapshot rejected without targeting a shifted item");
    }
    Build(s,restorePage);
    bool passed=true;for(NSDictionary *check in checks)if(![check[@"passed"] boolValue])passed=false;
    NSDictionary *receipt=@{@"passed":@(passed),@"pages":@(visited.size()),@"items":@(described),@"visible":@(visible),@"checks":checks,
        @"nativeInstanceID":@(PPSSPP_ID),@"nativeFirstInstance":@(IsFirstInstance()),@"nativeSaveSettingsFlag":@(g_Config.bSaveSettings),
        @"real_native_host":@YES,@"user_values_restored":@YES,@"persistence_requires_native_close_and_reopen_test":@YES};
    NSData *data=[NSJSONSerialization dataWithJSONObject:receipt options:NSJSONWritingPrettyPrinted error:nil];
    [data writeToURL:NWPSPReportFile(@"PSPNativeSettingsContract.json") atomically:YES];
    if(!passed)throw std::runtime_error("Native settings contract test failed; see PSPNativeSettingsContract.json.");
}
}

void NWPSPObserveNativeSettingsSave(bool saved) {RecordNativeConfigState(@"native-GameSettingsScreen-save",saved);}

@implementation NWPSPNativeSettings
+ (void)open:(void (^)(NSDictionary *,NSString *))completion closed:(dispatch_block_t)closed {
    System_RunOnMainThread([completion,closed] {
        if (active || !g_screenManager || !g_screenManager->getDrawContext()) {
            dispatch_async(dispatch_get_main_queue(),^{completion(nil,@"Impostazioni PSP non ancora disponibili.");}); return;
        }
        auto session=std::make_shared<Session>(); active=session;
        NWPSPSettingsPresentation(true);
        std::weak_ptr<Session> weak=session;
        session->screen=new NativeSettingsScreenHost(PSP_IsInited()?PSP_CoreParameter().fileToStart:Path(), [weak] {
            if(auto s=weak.lock()){s->closed=true;s->screen=nullptr;if(active==s)active.reset();}
        }, closed);
        session->host=std::make_unique<NativeSettingsPageHost>(session->screen);
        g_screenManager->push(session->screen);
        g_screenManager->ProcessScreenSwitches();
        RecordNativeConfigState(@"native-settings-open");
        NSDictionary *schema=Snapshot(*session);
        dispatch_async(dispatch_get_main_queue(),^{completion(schema,nil);});
    });
}
+ (void)command:(NSString *)command values:(NSDictionary *)values completion:(void (^)(NSDictionary *,NSString *,BOOL))completion {
    System_RunOnMainThread([command,values,completion] {
        auto s=active;
        if (!s || !s->screen || s->closed) { dispatch_async(dispatch_get_main_queue(),^{completion(nil,@"Impostazioni chiuse.",NO);});return; }
        NSString *error=nil; BOOL native=NO; NSDictionary *schema=nil;
        try {
            if ([command isEqualToString:@"close"]) {
                RecordNativeConfigState(@"native-settings-close-request");
                if(g_screenManager->HasScreenAbove(s->screen)) {
                    NSDictionary *pending=Snapshot(*s);
                    dispatch_async(dispatch_get_main_queue(),^{completion(pending,@"Completa o annulla il pannello nativo prima di chiudere.",YES);});return;
                }
                s->screen->TriggerFinish(DR_BACK); return;
            }
            if(g_screenManager->HasScreenAbove(s->screen)) throw std::runtime_error("Completa prima il pannello nativo aperto.");
            if ([command isEqualToString:@"page"]) {
                Build(*s,ST(values[@"page"]));
                if(!s->contractTestRan && [NSProcessInfo.processInfo.arguments containsObject:@"--uitesting-psp-settings-contract"]) {
                    s->contractTestRan=true;ContractTests(*s);
                }
            }
            else if ([command isEqualToString:@"set"] || [command isEqualToString:@"native"] || [command isEqualToString:@"activate-native"]) {
                const auto index=ResolveItem(*s,values);
                const auto &item=s->page->Items()[index]; auto *view=s->items[index];
                if ([command isEqualToString:@"native"]) {
                    s->screen->OpenNativeSettingsPath(s->routes[s->current].tag.c_str(),s->nativePath,(int)index);
                    native=YES;
                } else if ([command isEqualToString:@"activate-native"]) {
                    if (view && view->IsEnabled()) {
                        if(auto *click=dynamic_cast<UI::Clickable *>(view)) { UI::EventParams e{};e.v=view;click->OnClick.Dispatch(e); }
                    }
                    native=YES;
                } else {
                    Mutate(*s,item,view,values[@"value"],&error);
                    if (g_screenManager->HasScreenAbove(s->screen)) native=YES;
                    if (!native) Build(*s,s->current);
                }
            }
            schema=Snapshot(*s);
        } catch(const std::exception &e) {
            error=NS(e.what());
            native=g_screenManager->HasScreenAbove(s->screen);
        }
        dispatch_async(dispatch_get_main_queue(),^{completion(schema,error,native);});
    });
}
+ (void)nativeRootVisible:(void (^)(BOOL))completion {
    System_RunOnMainThread([completion] { BOOL visible=active && active->screen && g_screenManager && g_screenManager->topScreen()==active->screen;
        dispatch_async(dispatch_get_main_queue(),^{completion(visible);}); });
}
@end
