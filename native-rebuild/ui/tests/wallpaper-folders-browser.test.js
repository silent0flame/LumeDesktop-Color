import test from "node:test";
import assert from "node:assert/strict";
import {createServer} from "node:http";
import {readFile,mkdir} from "node:fs/promises";
import {createRequire} from "node:module";
import {homedir} from "node:os";
import path from "node:path";
import {fileURLToPath} from "node:url";

test("folder tabs, preview, per-display controls and external handoff",{
  skip:process.env.LUME_UI_BROWSER_TESTS!=="1",timeout:45000
},async()=>{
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
      return route.fulfill({contentType:video?"video/mp4":"image/webp",body:video?movie:cover,
        headers:{"Access-Control-Allow-Origin":"http://127.0.0.1:"+server.address().port}});
    });
    await page.route("https://**",route=>route.abort());
    await page.addInitScript(()=>{
      const url="http://127.0.0.1:51515/"+"a".repeat(64)+"/media.webp";
      const listeners=new Set(),commands=window.sent=[];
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
    assert.deepEqual(errors,[]);
  }finally{await browser?.close();await new Promise(resolve=>server.close(resolve));}
});
