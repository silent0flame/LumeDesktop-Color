#include "platform/windows/organizer/organizer_icons.h"
#include "platform/windows/shell_location.h"
#include "platform/windows/organizer/organizer_icon_client.h"
#include <windows.h>
#include <algorithm>
#include <deque>
#include <future>
#include <map>
#include <mutex>
#include <set>
#include <string_view>
#include <thread>

namespace lume::platform::windows {
namespace {
std::atomic_uint workers{0};
bool Local(const std::wstring& path){
    return path.size()>=3&&path.size()<=32767&&
        ((path[0]>=L'A'&&path[0]<=L'Z')||(path[0]>=L'a'&&path[0]<=L'z'))&&
        path[1]==L':'&&(path[2]==L'\\'||path[2]==L'/')&&path.find(L'\0')==std::wstring::npos;
}
// Shell icons often have long spans of transparent or solid pixels. Keep
// literal pixels between those spans, without quantizing colours or alpha.
struct PackedIcon {
    struct Run { unsigned start, count; std::uint32_t color; };
    unsigned width, height;
    std::vector<Run> runs;
    std::vector<std::uint32_t> literals;
    std::weak_ptr<const WidgetBitmap> displayed;

    static std::shared_ptr<PackedIcon> TryPack(const WidgetBitmap& image) {
        const auto& src=image.pixels;
        if(src.size()<1024)return {};
        auto result=std::make_shared<PackedIcon>();
        result->width=image.width;
        result->height=image.height;
        unsigned saved=0;
        // Any eight-pixel run starting at i through i+6 contains this pair.
        // Skip all seven candidates together for high-detail images.
        for(unsigned i=0;i+8<=src.size();){
            if(src[i+6]!=src[i+7]){i+=7;continue;}
            const unsigned first=i++;
            while(i<src.size()&&src[i]==src[first])++i;
            if(i-first<8)continue;
            result->runs.push_back({first,i-first,src[first]});
            saved+=i-first;
        }
        // Skip marginal gains, including the actual allocated run capacity.
        const auto bytes=(src.size()-saved)*sizeof(src[0])+result->runs.capacity()*sizeof(Run)+sizeof(PackedIcon);
        if(bytes>src.size()*sizeof(src[0])*3/4)return {};
        result->literals.reserve(src.size()-saved);
        auto from=src.begin();
        for(const auto& run:result->runs){
            result->literals.insert(result->literals.end(),from,src.begin()+run.start);
            from=src.begin()+run.start+run.count;
        }
        result->literals.insert(result->literals.end(),from,src.end());
        return result;
    }
    std::shared_ptr<const WidgetBitmap> Expand()const{
        auto image=std::make_shared<WidgetBitmap>();
        image->width=width;
        image->height=height;
        auto& dst=image->pixels;
        dst.reserve(width*height);
        auto from=literals.begin();
        for(const auto& run:runs){
            const auto end=from+(run.start-dst.size());
            dst.insert(dst.end(),from,end);
            dst.insert(dst.end(),run.count,run.color);
            from=end;
        }
        dst.insert(dst.end(),from,literals.end());
        return image;
    }
};
}
unsigned OrganizerIconPixelsForDpi(unsigned dpi){
    // Grid icons are 44 DIP (list/collapsed icons are smaller). Keep the
    // original 64px floor and request real pixels for higher-DPI displays.
    return static_cast<unsigned>(std::clamp<std::uint64_t>(
        (static_cast<std::uint64_t>(dpi)*44+95)/96,64,256));
}
struct OrganizerIconCache::Impl {
    struct CachedIcon {
        std::shared_ptr<const WidgetBitmap> pixels;
        std::shared_ptr<PackedIcon> packed;
        unsigned requestedSize=0;
        ULONGLONG retryAfter=0;
        std::uint64_t used=0;
    };
    Impl(Loader loader,bool keepRecent,std::size_t maxWanted)
        : loader(std::move(loader)),keepRecent(keepRecent),maxWanted(maxWanted){}
    ~Impl(){Stop();}
    // Called under mutex. Active paths never lose their pixels to another tab.
    void Trim(){
        const auto budget=std::max(MaxIconPaths,wanted.size());
        if(cache.size()>budget+1){
            std::vector<decltype(cache)::iterator> inactive;
            for(auto it=cache.begin();it!=cache.end();++it)
                if(!wanted.count(it->first))inactive.push_back(it);
            const auto expired=std::min(inactive.size(),cache.size()-budget);
            std::partial_sort(inactive.begin(),inactive.begin()+expired,inactive.end(),
                [](auto a,auto b){return a->second.used<b->second.used;});
            for(std::size_t i=0;i<expired;++i){
                attempts.erase(inactive[i]->first);
                cache.erase(inactive[i]);
            }
        }
        while(cache.size()>budget){
            auto oldest=cache.end();
            for(auto it=cache.begin();it!=cache.end();++it)
                if(!wanted.count(it->first)&&(oldest==cache.end()||it->second.used<oldest->second.used))oldest=it;
            if(oldest==cache.end())break;
            attempts.erase(oldest->first);cache.erase(oldest);
        }
    }
    bool SetPaths(const std::vector<std::wstring>& paths,Notify nextNotify,unsigned pixelSize,
                  std::size_t hotPrefix=static_cast<std::size_t>(-1)){
        if(!pixelSize||pixelSize>256)return false;
        std::set<std::wstring> nextWanted;
        for(const auto& path:paths){
            if(!Local(path)&&!IsDockShellTarget(path))return false;
            nextWanted.insert(path);
        }
        // Count unique paths: the Dock often supplies the same executable via
        // pinned, running and launchpad entries. Validate before touching the
        // live cache so a rejected update keeps the previous icons.
        if(nextWanted.size()>maxWanted)return false;
        if(nextWanted.empty()&&!keepRecent){Stop();return true;}
        bool launch=false,reap=false;
        {
            std::lock_guard<std::mutex> lock(mutex);
            wanted=std::move(nextWanted);notify=std::move(nextNotify);
            if(pixelSize!=requestedSize){requestedSize=pixelSize;attempts.clear();}
            for(auto it=cache.begin();it!=cache.end();){
                if(!keepRecent&&!wanted.count(it->first))it=cache.erase(it);
                else{if(wanted.count(it->first))it->second.used=++useSerial;++it;}
            }
            Trim();
            for(auto it=attempts.begin();it!=attempts.end();){
                if(!wanted.count(it->first)&&(!keepRecent||!cache.count(it->first)))it=attempts.erase(it);else ++it;
            }
            queue.clear();
            std::set<std::wstring_view> queued;
            for(std::size_t i=0;i<paths.size();++i){
                const auto& path=paths[i];
                const auto found=cache.find(path);
                if((found==cache.end()||found->second.requestedSize!=requestedSize)&&
                   !(path==loading&&loadingSize==requestedSize)&&
                   queued.insert(path).second)queue.push_back({path,i>=hotPrefix});
            }
            // The worker changes accepting under this same lock before ending
            // an empty batch. No enqueue can fall between that check and exit.
            reap=worker.joinable()&&!accepting;
            launch=!queue.empty()&&!accepting;
            if(launch)accepting=true;
        }
        if(reap)worker.join();
        if(launch){
            cancelled=false;
            std::promise<bool> ready;auto initialized=ready.get_future();
            try{
                worker=std::thread([this,ready=std::move(ready)]()mutable{Run(std::move(ready));});
            }catch(...){Stop();return false;}
            if(!initialized.get()){Stop();return false;}
        }
        return true;
    }
    void Run(std::promise<bool> ready){
        OrganizerIconExtractor extractor;
        ++workers;ready.set_value(true);
        for(;;){
            std::wstring path;unsigned pixelSize=0;bool compact=false;
            {
                std::lock_guard<std::mutex> lock(mutex);
                if(cancelled||queue.empty()){accepting=false;break;}
                compact=queue.front().compact;
                path=std::move(queue.front().path);queue.pop_front();loading=path;
                pixelSize=requestedSize;loadingSize=pixelSize;
                ++attempts[path];
            }
            std::shared_ptr<const WidgetBitmap> pixels;
            try{pixels=loader?loader(path,cancelled,pixelSize):extractor.Read(path,cancelled,pixelSize);}catch(...){}
            // Keep the bound even for an injected or faulty decoder.
            if(pixels&&(!pixels->width||!pixels->height||pixels->width>256||pixels->height>256||
                pixels->pixels.size()!=static_cast<std::size_t>(pixels->width)*pixels->height))pixels.reset();
            std::shared_ptr<PackedIcon> packed;
            if(compact&&pixels&&!cancelled){
                try{packed=PackedIcon::TryPack(*pixels);}catch(const std::bad_alloc&){}
            }
            Notify callback;
            {
                std::lock_guard<std::mutex> lock(mutex);
                loading.clear();loadingSize=0;
                if(cancelled){accepting=false;break;}
                const bool active=wanted.count(path)!=0;
                if((active||keepRecent)&&pixelSize==requestedSize){
                    // A cold Shell lookup may fail once. Retry only inside this
                    // finite batch; a permanent miss must not retain a worker
                    // or restart extraction on every repaint.
                    if(!pixels&&active&&attempts[path]%2==1&&attempts[path]<6)queue.push_back({path,compact});
                    else{
                        auto& entry=cache[path];
                        if(pixels){
                            entry.packed=std::move(packed);
                            entry.pixels=entry.packed?nullptr:std::move(pixels);
                        }
                        entry.used=++useSerial;
                        entry.retryAfter=GetTickCount64()+(attempts[path]<=2?5000:30000);
                        entry.requestedSize=pixelSize;if(active)callback=notify;
                        Trim();
                    }
                }
            }
            if(callback){try{callback();}catch(...){}}
        }
        extractor.Stop();--workers;
    }
    bool RetryMissing(){
        std::vector<std::wstring> paths;Notify callback;unsigned size=0;bool retry=false;
        {
            std::lock_guard<std::mutex> lock(mutex);
            for(auto& [path,entry]:cache)
                if(wanted.count(path)&&!entry.pixels&&!entry.packed&&entry.requestedSize==requestedSize&&attempts[path]<6&&GetTickCount64()>=entry.retryAfter){
                    entry.requestedSize=0;retry=true;
                }
            if(!retry)return true;
            paths.assign(wanted.begin(),wanted.end());callback=notify;size=requestedSize;
        }
        return SetPaths(paths,std::move(callback),size);
    }
    void Suspend(){
        cancelled=true;
        if(worker.joinable())worker.join();
        std::lock_guard<std::mutex> lock(mutex);
        wanted.clear();queue.clear();loading.clear();loadingSize=0;notify={};accepting=false;
    }
    void Stop(){
        Suspend();
        std::lock_guard<std::mutex> lock(mutex);
        cache.clear();attempts.clear();
    }
    std::shared_ptr<const WidgetBitmap> Find(const std::wstring& path)const{
        std::shared_ptr<PackedIcon> packed;
        {
            std::lock_guard<std::mutex> lock(mutex);
            const auto it=cache.find(path);
            if(it==cache.end())return {};
            packed=it->second.packed;
            if(!packed)return it->second.pixels;
            if(auto image=packed->displayed.lock())return image;
        }
        // The canvas owns displayed pixels across frames. A weak reference
        // lets them go with the last consumer, even after a search or scroll.
        auto image=packed->Expand();
        std::lock_guard<std::mutex> lock(mutex);
        if(auto other=packed->displayed.lock())return other;
        packed->displayed=image;
        return image;
    }
    Loader loader;const bool keepRecent;const std::size_t maxWanted;Notify notify;std::thread worker;
    mutable std::mutex mutex;bool accepting=false;
    std::atomic_bool cancelled{false};
    std::set<std::wstring> wanted;
    std::map<std::wstring,CachedIcon> cache;
    std::map<std::wstring,unsigned> attempts;
    struct Request {std::wstring path;bool compact;};
    std::deque<Request> queue;std::wstring loading;
    unsigned requestedSize=64,loadingSize=0;
    std::uint64_t useSerial=0;
};
OrganizerIconCache::OrganizerIconCache(Loader loader,bool keepRecent,std::size_t maxWanted)
    :impl_(std::make_unique<Impl>(std::move(loader),keepRecent,maxWanted)){}
OrganizerIconCache::~OrganizerIconCache()=default;
bool OrganizerIconCache::SetPaths(const std::vector<std::wstring>& paths,Notify notify,unsigned pixelSize,std::size_t hotPrefix){return impl_->SetPaths(paths,std::move(notify),pixelSize,hotPrefix);}
bool OrganizerIconCache::RetryMissing(){return impl_->RetryMissing();}
std::shared_ptr<const WidgetBitmap> OrganizerIconCache::Find(const std::wstring& path)const{return impl_->Find(path);}
std::size_t OrganizerIconCache::CachedPaths()const{std::lock_guard<std::mutex> lock(impl_->mutex);return impl_->cache.size();}
void OrganizerIconCache::Suspend(){impl_->Suspend();}
void OrganizerIconCache::Stop(){impl_->Stop();}
unsigned OrganizerIconCache::ActiveWorkers(){return workers.load();}
}
