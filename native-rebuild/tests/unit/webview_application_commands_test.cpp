#include "platform/windows/webview_page_window.h"
#include "vendor/nlohmann/json.hpp"
#include <iostream>

namespace {
lume::platform::windows::WebViewPageWindow* active = nullptr;
bool timedOut = false;
void CALLBACK Deadline(HWND, UINT, UINT_PTR timer, DWORD) {
    KillTimer(nullptr, timer);
    timedOut = true;
    if (active) active->RequestClose();
}

// The verification profile is isolated from the desktop. Exercise the real
// document and bridge, keeping the downloaded JSON in memory for reimport.
int DesktopThemes() {
    using namespace lume;
    using Json=nlohmann::json;
    platform::windows::WebViewPageWindow window;
    active=&window;
    bool passed=false;
    unsigned covers=0,links=0;
    Json spectrum=Json::parse(R"({"version":1,"type":"spectrum-state","enabled":false,"running":false,
        "locked":false,"material":"none","materialStatus":"inactive","loadStatus":"loaded","error":"",
        "width":880,"height":120,"result":"snapshot","saved":false,"instance":1,"instances":1,
        "style":"blocks","scale":120,"followCover":true,"color":"#112233",
        "pulse":{"barWidth":9,"barGap":1},"blocks":{"barWidth":4,"barGap":1},"waves":{"barWidth":5,"barGap":1}})");
    Json accent=Json::parse(R"({"version":1,"type":"wallpaper-accent-state","enabled":true,"strength":35,
        "targets":["clock","spectrum"],"color":12345,"saved":true})");
    const auto post=[&](const Json& value){
        const auto text=value.dump(-1,' ',true);
        window.Post({text.begin(),text.end()});
    };
    window.ConfigureApplicationCommands([&](std::wstring_view message){
        const auto json=Json::parse(message);
        if(!json.is_object())return;
        if(json.value("scope","")=="theme-fixture"){
            if(json.value("action","")=="change"){
                if(links||covers){window.RequestClose();return;}
                spectrum["followCover"]=false;accent["enabled"]=false;
                post(spectrum);post(accent);
            }else{
                passed=json.value("action","")=="done"&&covers==1&&links==1;
                if(!passed)std::cerr<<"theme probe: "<<json.dump()<<'\n';
                window.RequestClose();
            }
        }else if(json.value("action","")=="wallpaperAccent"){
            if(covers!=1||json.at("enabled")!=true||json.at("strength")!=35||json.at("targets")!=accent["targets"]){
                window.RequestClose();return;
            }
            ++links;accent["enabled"]=true;post(accent);
        }
    });
    const auto timer=SetTimer(nullptr,0,22000,Deadline);
    const auto result=window.Run(GetModuleHandleW(nullptr),[&](ui::PageCommand command){
        if(command==ui::PageCommand::Ready){post(spectrum);post(accent);}
        if(command==ui::PageCommand::SpectrumFollowCoverOn){
            ++covers;spectrum["followCover"]=true;spectrum["saved"]=true;spectrum["result"]="applied";
            post(spectrum);
        }
        return std::wstring{};
    },true,LR"JS((async()=>{
        const send=(action,error='')=>chrome.webview.postMessage({scope:'theme-fixture',action,error});
        const find=s=>document.querySelector(s),click=s=>find(s).click();
        const wait=async(predicate,step)=>{
            for(let i=0;i<100;i++){
                if(predicate())return;
                await new Promise(resolve=>setTimeout(resolve,30));
            }
            throw Error(step+' '+find('[data-theme-status]')?.textContent);
        };
        try{
            localStorage.removeItem('lume.desktop.themes.v1');
            click('[data-view="desktopBeauty"]');
            await wait(()=>find('[data-accent-enabled]')?.checked,'initial state');
            const name='WebView2-靛蓝';
            find('[data-theme-name]').value=name;
            click('[data-theme-save]');
            const stored=()=>JSON.parse(localStorage.getItem('lume.desktop.themes.v1'));
            if(stored()[0].name!==name)throw Error('save');
            let blob,filename;
            const create=URL.createObjectURL;
            URL.createObjectURL=file=>{blob=file;return create(file);};
            document.addEventListener('click',e=>{
                if(e.target.matches('a[download]')){filename=e.target.download;e.preventDefault();}
            },true);
            click('[data-theme-export]');
            URL.createObjectURL=create;
            const theme=JSON.parse(await blob.text());
            if(filename!=='Lume-'+name+'.json'||!theme.components.spectrum.followCover||
               !theme.accent.enabled||'color' in theme.accent)throw Error('export');
            click('[data-theme-remove]');click('[data-theme-confirm]');
            if(stored().length)throw Error('remove');
            const transfer=new DataTransfer();
            transfer.items.add(new File([blob],filename,{type:'application/json'}));
            const input=find('[data-theme-file]');
            input.files=transfer.files;input.dispatchEvent(new Event('change',{bubbles:true}));
            await wait(()=>stored()[0]?.name===name,'import');
            send('change');
            await wait(()=>!find('[data-accent-enabled]').checked,'change');
            click('[data-theme-apply]');
            await wait(()=>find('[data-accent-enabled]').checked&&!find('[data-theme-list]').inert,'switch');
            send('done');
        }catch(e){send('failed',String(e));}
    })())JS");
    KillTimer(nullptr,timer);active=nullptr;
    if(result||timedOut||!passed){
        std::cerr<<"FAIL: WebView2 theme round trip, covers="<<covers<<" links="<<links<<'\n';return 1;
    }
    std::cout<<"PASS: WebView2 theme save, export, import, spectrum and wallpaper sync\n";
    return 0;
}
}

int main(int argc,char** argv) {
    if(argc==2&&std::string_view(argv[1])=="--themes")return DesktopThemes();
    using namespace lume;
    platform::windows::WebViewPageWindow window;
    active = &window;
    int settings = 0, account = 0;
    bool valid = true;
    window.ConfigureApplicationCommands([&](std::wstring_view message) {
        const auto json = nlohmann::json::parse(message);
        const auto scope = json.value("scope", "");
        const auto action = json.value("action", "");
        // The real page asks for its initial settings and account state at startup.
        if (action == "snapshot" && (scope == "app-settings" || scope == "account")) return;
        if (scope == "app-settings") {
            valid = valid && action == "language" && json.value("value", "") == "en";
            ++settings;
        } else if (scope == "account") {
            valid = valid && action == "login" && !json.contains("value");
            ++account;
        } else valid = false;
        if (settings == 1 && account == 1) window.RequestClose();
    });
    const auto timer = SetTimer(nullptr, 0, 12000, Deadline);
    const auto result = window.Run(GetModuleHandleW(nullptr), [](ui::PageCommand) {
        return std::wstring{};
    }, true, LR"JS(
        chrome.webview.postMessage({version:1,scope:"account",action:"login",value:"x".repeat(9000)});
        chrome.webview.postMessage({version:1,scope:"app-settings",action:"language",value:"en"});
        chrome.webview.postMessage({version:1,scope:"account",action:"login"});
    )JS");
    KillTimer(nullptr, timer);
    active = nullptr;
    if (result || timedOut || !valid || settings != 1 || account != 1) {
        std::cerr << "FAIL: trusted bounded application messages were not deferred exactly once\n";
        return 1;
    }
    std::cout << "PASS: real WebView2 dispatches bounded settings/account messages outside COM events\n";
    return 0;
}
