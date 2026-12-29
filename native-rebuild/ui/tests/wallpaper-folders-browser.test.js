import test from "node:test";
import assert from "node:assert/strict";
import {createServer} from "node:http";
import {readFile,mkdir} from "node:fs/promises";
import {createRequire} from "node:module";
import {homedir} from "node:os";
import path from "node:path";
import {fileURLToPath} from "node:url";

const options={skip:process.env.LUME_UI_BROWSER_TESTS!=="1",timeout:45000};
async function folderBrowser(run){
  const root=path.resolve(process.env.LUME_UI_PAYLOAD_ROOT||fileURLToPath(new URL("../",import.meta.url)));
  const server=createServer(async(req,res)=>{
    try {
      const pathname=new URL(req.url,"http://localhost").pathname;
      const file=path.resolve(root,pathname==="/"?"index.html":"."+decodeURIComponent(pathname));
      if(!file.startsWith(root+path.sep))return res.writeHead(403).end();
      const type={".html":"text/html",".js":"text/javascript",".css":"text/css",".webp":"image/webp"};
      res.setHeader("Content-Type",type[path.extname(file)]||"application/octet-stream");
      res.end(await readFile(file));
    }catch{res.writeHead(404).end();}
  });
  await new Promise(resolve=>server.listen(0,"127.0.0.1",resolve));
  const {chromium}=createRequire(import.meta.url)(process.env.LUME_PLAYWRIGHT_DIR||
    path.join(homedir(),".cache/codex-runtimes/codex-primary-runtime/dependencies/node/node_modules/playwright"));
  let browser;
  try {
    browser=await chromium.launch({headless:true,executablePath:process.env.LUME_BROWSER_EXECUTABLE});
    const page=await browser.newPage({viewport:{width:1280,height:800}});
    page.setDefaultTimeout(5000);
    const errors=[];page.on("pageerror",error=>errors.push(error.message));
    const cover=await readFile(path.join(root,"assets/black-texture.webp"));
    const movie=process.env.LUME_UI_TEST_VIDEO?await readFile(process.env.LUME_UI_TEST_VIDEO):null;
    await page.route("http://127.0.0.1:51515/**",route=>{
      const video=route.request().url().endsWith(".mp4");
      const range=video&&movie&&/^bytes=(\d+)-$/.exec(route.request().headers().range);
      if(range){
        const start=Number(range[1]);
        return route.fulfill({status:206,contentType:"video/mp4",body:movie.subarray(start),
          headers:{"Access-Control-Allow-Origin":"http://127.0.0.1:"+server.address().port,
            "Accept-Ranges":"bytes","Content-Range":`bytes ${start}-${movie.length-1}/${movie.length}`}});
      }
      return route.fulfill({contentType:video?"video/mp4":"image/webp",body:video?movie:cover,
        headers:{"Access-Control-Allow-Origin":"http://127.0.0.1:"+server.address().port}});
    });
    await page.route("https://**",route=>route.abort());
    await page.addInitScript(()=>{
      const url="http://127.0.0.1:51515/"+"a".repeat(64)+"/media.webp";
      const listeners=new Set(),commands=window.sent=[];
      window.setHostVisible=visible=>{
        for(const fn of listeners)fn({data:{version:1,type:"visibility",visible}});
      };
      const roots=[{id:"folder-1",automatic:true,online:true,count:43,name:"Workshops"}];
      const folders={loaded:true,discover:true,roots,scanning:false,engineRunning:true,truncated:false,skipped:2,
        favorites:[],recent:[],rotations:[]};
      const folderItems=Array.from({length:43},(_,i)=>({id:"mount-"+i,rootId:"folder-1",title:"Gallery "+i,
        kind:i===0?"image":i===1?"web":"scene",url:i===0?url:"",thumbnail:url,engine:i!==0,bytes:12345,modified:i}));
      folderItems[41].kind="video";folderItems[41].url=url.replace(".webp",".mp4");
      folderItems[40].kind="web";
      const displays=["1","24"].map((id,i)=>({id,name:"Display "+id,width:1920,height:1080,primary:i===0,
        engineMonitor:1-i,wallpaperId:"",state:"stopped",autoPaused:false,fit:"cover",volume:0,error:""}));
      const state={version:1,type:"wallpaper-state",revision:0,status:"idle",error:"",loadStatus:"fresh",playerAvailable:true,
        catalogStatus:"ready",catalogError:"",catalog:[],library:[],displays,pauseFullscreen:false,
        download:{id:"",status:"idle",received:0,total:0,error:""}};
      window.refreshGallery=label=>{
        for(const item of folderItems)item.title=label+" "+item.id;
        state.revision++;
        for(const fn of listeners)fn({data:structuredClone(state)});
      };
      window.chrome={webview:{addEventListener:(_,fn)=>listeners.add(fn),removeEventListener:(_,fn)=>listeners.delete(fn),
        postMessage(cmd) {
          if(cmd!=="v1|ready"&&cmd.scope!=="wallpaper")return;
          commands.push(cmd);
          if(cmd.action==="scanFolders")Object.assign(state,{folders,folderItems});
          if(cmd.action==="folderFavorite")folders.favorites=cmd.value?[cmd.id]:[];
          if(cmd.action==="apply")Object.assign(displays.find(d=>d.id===cmd.display),{state:"playing",wallpaperId:cmd.id});
          if(cmd.action==="folderRotation")folders.rotations=[{display:cmd.display,minutes:cmd.value}];
          if(cmd.action==="openEngine"&&cmd.id==="mount-41") {
            displays[1].openingEngine=cmd.id;
            delete displays[0].engineMonitor;
          }
          if(["refresh","refreshVideos"].includes(cmd.action))return;
          queueMicrotask(()=>{state.revision++;for(const fn of listeners)fn({data:structuredClone(state)});});
        }}};
    });
    const click=key=>page.locator('[data-folder="source"][data-key="'+key+'"]').click();
    const last=()=>page.evaluate(()=>window.sent.at(-1));
    const reveal=async id=>{
      await page.getByRole("button",{name:/在资源管理器中显示|Show in File Explorer/}).click();
      assert.deepEqual(await last(),{version:1,scope:"wallpaper",action:"revealFile",id});
    };
    const screenshot=async name=>{
      if(!process.env.LUME_UI_SCREENSHOT_DIR)return;
      await mkdir(process.env.LUME_UI_SCREENSHOT_DIR,{recursive:true});
      await page.screenshot({path:path.join(process.env.LUME_UI_SCREENSHOT_DIR,name+".png")});
    };
    await page.goto("http://127.0.0.1:"+server.address().port+"/");
    await page.locator('[data-view="wallpaperLocal"]').first().click();
    await run({page,click,last,reveal,screenshot,movie});
    assert.deepEqual(errors,[]);
  }finally{await browser?.close();await new Promise(resolve=>server.close(resolve));}
}

test("hidden gallery applies only the latest scan when shown",options,()=>
  folderBrowser(async({page,click})=>{
    await click("engine");
    await page.locator(".folder-cover").first().waitFor();
    const counts=await page.evaluate(()=>{
      window.setHostVisible(false);
      const observer=new MutationObserver(()=>{});
      observer.observe(document.querySelector(".wallpaper-grid"),{childList:true});
      for(let i=1;i<=20;i++)window.refreshGallery("Refresh "+i);
      const hidden=observer.takeRecords().length;
      const sources=document.querySelectorAll(".folder-cover img[src]").length;
      window.setHostVisible(true);
      window.setHostVisible(true);
      const restored=observer.takeRecords().length;
      observer.disconnect();
      return {hidden,sources,restored};
    });
    assert.deepEqual(counts,{hidden:0,sources:0,restored:1});
    assert.match(await page.locator(".folder-caption strong").first().textContent(),/^Refresh 20 /);
    await page.waitForFunction(()=>document.querySelector(".folder-cover img")?.naturalWidth>0);
    await page.evaluate(()=>window.refreshGallery("Live"));
    assert.match(await page.locator(".folder-caption strong").first().textContent(),/^Live /);
  }));

test("hidden gallery drops media sources and restores the paused detail in place",options,()=>
  folderBrowser(async({page,click,movie})=>{
    await click("engine");
    await page.locator('.folder-cover[data-key="mount-41"]').click();
    const video=page.locator(".folder-preview video");
    if(movie)await page.waitForFunction(()=>document.querySelector(".folder-preview video")?.currentTime>0.1);
    const time=await video.evaluate(v=>{v.pause();return v.currentTime;});
    const sources=()=>page.locator(".folder-cover img[src], .folder-preview video[src]").count();
    assert.equal(await sources(),37);
    await page.evaluate(()=>{window.setHostVisible(false);window.setHostVisible(false);});
    console.log("hidden gallery sources",await sources(),"video buffered ranges",await video.evaluate(v=>v.buffered.length));
    assert.equal(await sources(),0);
    assert.ok(await video.evaluate(v=>v.paused&&!v.hasAttribute("poster")&&!v.buffered.length));
    await page.evaluate(()=>window.setHostVisible(true));
    await page.waitForFunction(()=>document.querySelector(".folder-cover img")?.naturalWidth>0);
    assert.equal(await sources(),37);
    if(movie){
      await page.waitForFunction(()=>document.querySelector(".folder-preview video")?.readyState>=2);
      assert.ok(await video.evaluate((v,t)=>v.paused&&v.poster&&Math.abs(v.currentTime-t)<0.08,time));
    }
    assert.equal(await page.evaluate(()=>window.sent.some(c=>["apply","stop","openEngine"].includes(c.action))),false);
  }));

test("folder tabs, preview, per-display controls and external handoff",options,()=>
  folderBrowser(async({page,click,last,reveal,screenshot,movie})=>{
    await click("engine");
    await page.waitForFunction(()=>document.querySelector(".folder-cover img")?.naturalWidth>0);
    assert.equal(await page.locator(".folder-tile").count(),36);
    await screenshot("folders-gallery");
    if(movie) {
      await page.locator('.folder-cover[data-key="mount-41"]').hover();
      await page.waitForFunction(()=>document.querySelector(".folder-cover video")?.currentTime>0);
      assert.equal(await page.locator(".folder-cover video").evaluate(v=>v.muted),true);
      await page.locator(".folder-cover").first().hover();
      assert.equal(await page.locator(".folder-cover video").count(),0);
    }
    await page.locator('.folder-tile .folder-star').first().click();
    await click("favorites");
    assert.equal(await page.locator(".folder-tile").count(),1);
    await page.locator(".folder-cover").click();
    assert.equal(await page.locator("dialog [data-folder=apply]").count(),0);
    await reveal("mount-42");
    assert.equal(await page.locator("[data-folder-select=monitor]").count(),0);
    await page.locator("[data-folder=openEngine]").click();
    assert.deepEqual(await last(),{version:1,scope:"wallpaper",action:"openEngine",id:"mount-42",display:"1",value:1});
    await page.keyboard.press("Escape");
    await click("disk");
    await page.locator(".folder-cover").click();
    await reveal("mount-0");
    await page.selectOption("[data-folder-select=display]","24");
    await page.locator("dialog [data-folder=apply]").click();
    assert.equal((await last()).display,"24");
    await page.selectOption("[data-folder-select=rotation]","15");
    assert.equal((await last()).value,15);
    await screenshot("folders-picture");
    await page.locator("[data-folder=close]").click();
    await page.setViewportSize({width:960,height:640});
    await click("engine");
    await screenshot("folders-compact");
    const [first,next]=await page.locator(".folder-tile").evaluateAll(tiles=>[tiles[0],tiles[3]].map(tile=>tile.getBoundingClientRect()));
    assert.ok(first.height>=136&&next.top>=first.bottom,"rows never overlap at compact width");
    assert.ok(await page.locator(".wallpaper-grid").evaluate(grid=>grid.clientHeight>150&&grid.scrollWidth<=grid.clientWidth+1));
    await page.locator('.folder-cover[data-key="mount-40"]').click();
    await reveal("mount-40");
    await page.keyboard.press("Escape");
    await page.locator('.folder-cover[data-key="mount-41"]').click();
    await reveal("mount-41");
    const display=page.locator("[data-folder-select=display]");
    const open=page.locator("[data-folder=openEngine]");
    assert.equal(await display.count(),1);
    assert.equal(await display.inputValue(),"24");
    assert.equal(await page.locator("[data-folder-select=monitor]").count(),0);
    assert.equal(await page.locator("[data-folder-release]").getAttribute("data-key"),"24");
    await screenshot("folders-before-handoff");
    await open.click();
    assert.deepEqual(await last(),{version:1,scope:"wallpaper",action:"openEngine",id:"mount-41",display:"24",value:0});
    assert.equal(await page.evaluate(()=>window.sent.some(cmd=>cmd.action==="stop")),false);
    await page.waitForSelector("[data-folder=openEngine]:disabled");
    assert.equal(await page.locator("[data-folder-release]").count(),0);
    if(movie)assert.ok(await page.locator(".folder-preview video").evaluate(v=>v.paused));
    await screenshot("folders-handoff");
    await display.selectOption("1");
    assert.ok(await open.isDisabled(),"do not guess when the managed mapping is missing");
    await page.selectOption("[data-folder-select=monitor]","1");
    assert.ok(await open.isEnabled());
    await display.selectOption("24");
    assert.ok(await open.isDisabled(),"pending transfer is scoped to its display");
    await page.locator("[data-folder=close]").click();
    await page.locator("[data-folder=manage]").click();
    await page.locator("dialog [data-folder=addFolder]").click();
    assert.equal((await last()).action,"addFolder");
    await page.locator("[data-folder=close]").click();
    await click("managed");
    assert.ok(await page.locator("[data-wallpaper-action=import]").isVisible());
    await click("disk");
    await page.locator(".folder-cover").click();
    await page.waitForFunction(()=>document.querySelector(".folder-preview img")?.naturalWidth>0);
    await page.locator("[data-folder=color]").click();
    await page.waitForSelector("[data-studio]");
    assert.notEqual(await page.locator("[data-style-custom]").inputValue(),"#4865bd");
  }));

test("local and WE tags survive reload, filter previews, and never trigger playback",options,()=>
  folderBrowser(async({page,click,screenshot})=>{
    const name='海 & "夏" <img> 🌊';
    const action=key=>page.locator('[data-folder="'+key+'"]');
    const input=page.locator("dialog [data-tag-input]").first();
    const filter=page.locator("[data-folder-select=tag]");
    const chips=action("toggleTag");
    const ids=()=>action("detail").evaluateAll(nodes=>nodes.map(el=>el.dataset.key));
    const stored=()=>page.evaluate(()=>JSON.parse(localStorage.getItem("lume.wallpaper.tags.v1")));
    const search=async text=>{
      await page.locator(".SearchInput").fill(text);
      await page.locator(".SearchInput").press("Enter");
    };
    const noChanges=async()=>assert.deepEqual(await page.evaluate(()=>window.sent.filter(cmd=>
      cmd!=="v1|ready"&&!["scanFolders","refresh","refreshVideos"].includes(cmd.action))),[]);

    await click("disk");
    await action("random").click();
    assert.equal(await page.locator("dialog [data-folder=random]").count(),0);
    assert.equal(await action("apply").getAttribute("data-key"),"mount-0");
    await input.fill(name);
    await input.press("Enter");
    assert.equal(await chips.textContent(),name);
    assert.equal(await chips.getAttribute("aria-pressed"),"true");
    assert.equal(await chips.locator("img").count(),0);
    await action("close").click();
    assert.equal(await page.locator(".folder-tag").textContent(),name);
    await filter.selectOption(name);
    assert.deepEqual(await ids(),["mount-0"]);
    await click("engine");
    assert.equal(await filter.inputValue(),"");
    for(const id of ["mount-42","mount-40"]){
      await page.locator('.folder-cover[data-key="'+id+'"]').click();
      await chips.click();
      assert.equal(await chips.getAttribute("aria-pressed"),"true");
      await page.keyboard.press("Escape");
    }
    assert.deepEqual(await stored(),[{name,ids:["mount-0","mount-42","mount-40"]}]);
    await noChanges();
    await page.reload();
    await page.locator('[data-view="wallpaperLocal"]').first().click();
    await click("engine");
    await filter.selectOption(name);
    assert.deepEqual(await ids(),["mount-42","mount-40"]);
    await page.setViewportSize({width:960,height:640});
    await screenshot("folders-tag-filter");
    await page.locator(".folder-tools [data-folder=random]").click();
    const first=await action("openEngine").getAttribute("data-key");
    await page.locator("dialog [data-folder=random]").click();
    const second=await action("openEngine").getAttribute("data-key");
    assert.deepEqual([first,second].sort(),["mount-40","mount-42"]);
    await chips.click();
    assert.equal(await chips.getAttribute("aria-pressed"),"false");
    await action("close").click();
    assert.deepEqual(await ids(),[first]);
    await action("tags").click();
    await input.fill("  "+name+"  ");
    await action("newTag").click();
    assert.match(await page.locator(".folder-feedback").textContent(),/不重复|unique/);
    assert.equal((await stored()).length,1);
    const rename=page.locator("dialog li [data-tag-input]");
    assert.equal(await rename.inputValue(),name);
    await rename.fill("Café");
    await rename.press("Enter");
    await screenshot("folders-tag-manager");
    await action("close").click();
    assert.equal(await filter.inputValue(),"Café");
    await filter.selectOption("");
    await search("galleRY CAFE\u0301");
    assert.deepEqual(await ids(),[first]);
    await search("absent");
    assert.ok(await action("random").isDisabled());
    await search("");
    await filter.selectOption("Café");
    await action("tags").click();
    await action("confirmTag").click();
    await action("confirmTag").click();
    assert.equal((await stored()).length,1);
    await action("confirmTag").click();
    await action("deleteTag").click();
    assert.deepEqual(await stored(),[]);
    await action("close").click();
    assert.equal(await filter.count(),0);
    assert.equal((await ids()).length,36);
    await noChanges();
  }));

test("long tag lists preserve the edited row and show session-only storage failures",options,()=>
  folderBrowser(async({page,click})=>{
    await page.evaluate(()=>{
      const tags=Array.from({length:60},(_,i)=>({name:"很长的标签名称".repeat(4)+i,ids:[]}));
      localStorage.setItem("lume.wallpaper.tags.v1",JSON.stringify(tags));
    });
    await page.reload();
    await page.locator('[data-view="wallpaperLocal"]').first().click();
    await click("disk");
    await page.locator("[data-folder=tags]").click();
    await page.locator("[data-folder=confirmTag]").last().click();
    assert.ok(await page.locator("dialog ul").evaluate(ul=>ul.scrollTop>0));
    await page.locator("[data-folder=close]").click();
    await page.locator(".folder-cover").click();
    await page.evaluate(()=>{
      Object.defineProperty(window,"localStorage",{get:()=>{throw new Error("Storage disabled");}});
    });
    const tag=page.locator("[data-folder=toggleTag]").last();
    await tag.click();
    assert.equal(await tag.getAttribute("aria-pressed"),"true");
    assert.match(await page.locator(".folder-feedback").textContent(),/仅在本次会话|this session/);
    assert.ok(await tag.evaluate(el=>el.parentElement.scrollTop>0));
    await page.locator("[data-folder=close]").click();
    assert.ok(await page.locator(".folder-tag").evaluate(el=>el.clientWidth>0&&el.scrollWidth>el.clientWidth));
  }));
