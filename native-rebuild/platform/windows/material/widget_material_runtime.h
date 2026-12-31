#pragma once
#include "platform/windows/material/material_api.h"
#include "platform/windows/material/glass_scope.h"
#include <cstring>

namespace lume::platform::windows {
namespace material {
inline bool SameMaterialUpdate(const LumeMaterialParameters& current, const LumeMaterialParameters& next) {
    if (std::memcmp(&current, &next, sizeof(next)) == 0) return true;
    // Mouse-only updates are invisible on explicit frost. Keep all liquid
    // input (including during capture fallback), reduced motion, and updates
    // carrying external content, lenses or a timeline on their normal path.
    if ((next.frosted != 1 && next.frosted != 2) || next.size != sizeof(next) ||
        next.contentEnabled || next.lensOverride || next.timelineCount) return false;
    auto withoutContact = next;
    withoutContact.pressed = current.pressed;
    withoutContact.contactX = current.contactX;
    withoutContact.contactY = current.contactY;
    return std::memcmp(&current, &withoutContact, sizeof(current)) == 0;
}
}

enum class WidgetMaterialState { Detached, Starting, Ready, TransparentFallback };
// Reusable per-window lease; GPU devices and WGC sessions are shared inside the DLL.
class WidgetMaterialRuntime final {
public:
    WidgetMaterialRuntime()=default;
    ~WidgetMaterialRuntime(){Detach();}
    WidgetMaterialRuntime(const WidgetMaterialRuntime&)=delete;
    WidgetMaterialRuntime& operator=(const WidgetMaterialRuntime&)=delete;
    bool Attach(const LumeMaterialParameters&);
    bool Update(const LumeMaterialParameters&);
    void Detach();
    WidgetMaterialState State() const;
    LumeMaterialStatus Status() const;
    // The liquid glass settings of one scope (LumeMaterialParameters::studioScope),
    // for the surfaces attached now and later. Null restores the defaults. Any thread.
    static void SetStudioSettings(uint32_t scope,const LumeStudioSettings*);
private:
    HMODULE module_=nullptr;
    LumeMaterialHandle handle_=0;
    LumeMaterialUpdateFn update_=nullptr;
    LumeMaterialDetachFn detach_=nullptr;
    LumeMaterialInspectFn inspect_=nullptr;
    LumeMaterialParameters parameters_{};
    DWORD loadError_=0;
    bool attempted_=false;
    mutable bool diagnosticSeen_=false;
    mutable LumeMaterialStatus diagnosticPrevious_{};
    void RecordStatus(const LumeMaterialStatus&) const;
};
}
