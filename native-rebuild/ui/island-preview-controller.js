import {t} from './localization.js';

// Event-driven sample preview. Desktop playback never schedules frames.
export function createIslandPreviewController({send,getMode,onFrame,onTimeout=()=>{},setTimer=setTimeout,clearTimer=clearTimeout}) {
  let active=false,timer=null,pending=false,disposed=false,dirty=false,retries=0;
  const schedule=delay=>{if(timer!==null)clearTimer(timer);timer=active?setTimer(poll,delay):null;};
  const poll=()=>{timer=null;if(!active||disposed)return;
    if(pending){onTimeout();pending=false;if(++retries>2)return;}
    pending=true;dirty=false;
    if(!send(getMode())){pending=false;onTimeout();return;}
    if(pending)schedule(2500);
  };
  return {
    update(value){
      if(disposed||active===value)return;
      active=value;pending=false;retries=0;
      if(active)poll();else {if(timer!==null)clearTimer(timer);timer=null;send('stop');}
    },
    refresh(){if(active){retries=0;if(pending)dirty=true;else schedule(0);}},
    receive(frame){if(!active)return;pending=false;retries=0;
      if(timer!==null)clearTimer(timer);timer=null;
      onFrame(frame);if(dirty)schedule(0);else if(frame.animating&&!frame.error)schedule(16);
    },
    dispose(){if(disposed)return;if(timer!==null)clearTimer(timer);timer=null;if(active)send('stop');active=false;pending=false;disposed=true;},
  };
}

// The native sample is independent of the live island. Never keep its renderer
// allocated when the disclosure, settings page or manager window is hidden.
export function mountIslandSample(root,bridge) {
  let panel=null,visible=false,mode='compact',signature='',active=false;
  const display=(frame)=>{
    if(!panel?.open||!active||frame&&frame.mode!==mode)return;
    const image=panel.querySelector('img'),status=panel.querySelector('[role=status]');
    const failed=!frame||!!frame.error;
    status.hidden=!failed;
    status.textContent=failed?t('预览暂不可用','Preview unavailable'):'';
    image.hidden=failed;
    panel.querySelector('[data-sample-retry]').hidden=!failed;
    if(!failed)image.src=frame.image;
  };
  const controller=createIslandPreviewController({
    getMode:()=>mode,
    send:action=>{
      const slider=root.querySelector('#island-tint-strength[data-dragging]');
      if(action!=='stop'&&slider)return bridge.send('dynamicIsland',action==='compact'?'sampleCompact':'sampleExpanded',slider.valueAsNumber);
      return bridge.send('dynamicIsland','preview',action);
    },
    onFrame:display,onTimeout:()=>display(null),
  });
  const update=()=>{
    active=!!(visible&&panel?.open);
    controller.update(active);
  };
  const toggle=event=>{if(event.target===panel)update();};
  const click=event=>{
    const button=event.target.closest('[data-sample-mode],[data-sample-retry]');
    if(!button||!panel?.contains(button))return;
    if(button.dataset.sampleMode){
      mode=button.dataset.sampleMode;
      for(const choice of panel.querySelectorAll('[data-sample-mode]'))
        choice.setAttribute('aria-pressed',String(choice===button));
    }
    controller.refresh();
  };
  root.addEventListener('toggle',toggle,true);
  root.addEventListener('click',click);
  return {
    sync(state){
      const next=state.view==='dynamicIsland'?root.querySelector('[data-island-sample]'):null;
      if(panel!==next){controller.update(false);panel=next;mode='compact';active=false;}
      visible=state.visible&&!root.ownerDocument.hidden;
      const p=state.dynamicIsland;
      const key=[p.material,p.shape,p.size,p.tint,p.tintStrength,p.expandedLayout,p.clockStyle,p.calendarStyle,
        p.paint?.mode,p.paint?.from,p.paint?.to,p.paint?.direction,
        p.countdownStyle,p.countdownDate,p.countdownTitle,p.animationSpeed,p.bounce,state.dynamicIslandStatus==='error'].join('|');
      if(active&&visible&&panel?.open&&signature!==key)controller.refresh();
      signature=key;
      update();
    },
    refresh:controller.refresh,receive:controller.receive,
    dispose(){
      root.removeEventListener('toggle',toggle,true);
      root.removeEventListener('click',click);
      controller.dispose();
    },
  };
}
