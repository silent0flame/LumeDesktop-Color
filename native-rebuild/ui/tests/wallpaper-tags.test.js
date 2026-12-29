import test from "node:test";
import assert from "node:assert/strict";
import {editTags,readTags,saveTags,tagIndex,randomPreview} from "../wallpaper-tags.js";
import {localCollection} from "../wallpaper-folders.js";

test("tags normalize names and keep independent memberships across edits",()=>{
  const first=editTags([],"newTag","  Cafe\u0301 🌅 ","mount-1");
  assert.deepEqual(first,[{name:"Café 🌅",ids:["mount-1"]}]);
  assert.equal(editTags(first,"newTag","CAFÉ 🌅"),null);
  const more=editTags(first,"newTag","蓝 & <白>","mount-1");
  const both=editTags(more,"toggleTag","蓝 & <白>","mount-2");
  assert.deepEqual(tagIndex(both).get("mount-1"),["Café 🌅","蓝 & <白>"]);
  assert.equal(editTags(both,"renameTag","蓝 & <白>","Café 🌅"),null);
  const renamed=editTags(both,"renameTag","蓝 & <白>","夜晚");
  const removed=editTags(renamed,"toggleTag","夜晚","mount-1");
  assert.deepEqual(tagIndex(removed).get("mount-2"),["夜晚"]);
  assert.deepEqual(editTags(removed,"deleteTag","夜晚"),first);
  assert.equal(tagIndex(more).has("mount-2"),false);
  assert.equal(editTags(removed,"deleteTag","missing"),null);
});

test("tags reject malformed names, unknown IDs and excessive data",()=>{
  for(const name of [" ","x".repeat(33),"D:\\image","a/b","a:b","a\nb","a\u202eb","\ud801","\u200b"])
    assert.equal(editTags([],"newTag",name),null,name);
  for(const id of ["library-1","mount-x","mount-1.jpg","mount-"+ "1".repeat(21),"file:///d:/wallpaper.png"])
    assert.equal(editTags([],"newTag","Sky",id),null,id);
  const full=Array.from({length:64},(_,i)=>({name:String(i),ids:[]}));
  assert.equal(editTags(full,"newTag","Sky"),null);
  const assigned=[{name:"Sky",ids:Array.from({length:16384},(_,i)=>"mount-"+i)}];
  assert.equal(editTags(assigned,"toggleTag","Sky","mount-20000"),null);
  assert.equal(editTags(assigned,"toggleTag","Sky","mount-123")[0].ids.length,16383);
});

test("storage round trip retains only names and unique opaque IDs, including offline folders",t=>{
  const original=Object.getOwnPropertyDescriptor(globalThis,"localStorage");
  let raw;
  Object.defineProperty(globalThis,"localStorage",{configurable:true,value:{
    getItem:()=>raw,setItem:(_,value)=>{raw=value;}
  }});
  t.after(()=>{
    if(original)Object.defineProperty(globalThis,"localStorage",original);
    else delete globalThis.localStorage;
  });
  const tags=[{name:"Sky",ids:["mount-18446744073709551615"]}];
  assert.equal(saveTags([{...tags[0],ids:[...tags[0].ids,...tags[0].ids],url:"file:///secret.png"}]),true);
  assert.deepEqual(JSON.parse(raw),tags);
  assert.equal(saveTags([{name:"Sun",ids:["invalid"]}]),false);
  assert.deepEqual(readTags(),tags);
  for(raw of ["[{",'[{"name":"bad","ids":["file:///secret.png"]}]',"null",JSON.stringify([null])])
    assert.deepEqual(readTags(),[]);
  Object.defineProperty(globalThis,"localStorage",{get:()=>{throw new Error("Storage disabled");}});
  assert.deepEqual(readTags(),[]);
  assert.equal(saveTags(tags),false);
});

test("tag and title search intersects with folders, favorites, recents, media types and paging",()=>{
  const folderItems=Array.from({length:44},(_,i)=>({
    id:"mount-"+i,title:"Forest "+i,modified:i,engine:i>0,kind:i===0?"image":i===1?"web":"scene",
    rootId:i===0?"folder-0":"folder-1"
  }));
  const tags=[{name:"Café",ids:folderItems.map(x=>x.id)},{name:"Blue",ids:["mount-0","mount-1","mount-3"]}];
  const roots=[{id:"folder-0"},{id:"folder-1"}];
  const folders={roots,favorites:["mount-0","mount-1"],recent:["mount-1","mount-3"]};
  const results=(source,query="",tag="",kind="all",root="")=>localCollection({
    view:"wallpaperLocal",wallpaper:{folderItems,folders},folderBrowse:{tags,tag,source,root,sort:"newest"},
    wallpaperBrowse:{local:{kind,query,page:1}}
  });
  const collection=results("engine","CAFE\u0301");
  assert.equal(collection.total,43);
  assert.equal(collection.items.length,36);
  assert.equal(randomPreview(collection.matches,"",()=>0.999),"mount-1");
  assert.equal(randomPreview(collection.matches,"mount-1",()=>0.999),"mount-2");
  assert.equal(randomPreview(results("disk","forest BLUE").matches,"mount-0"),"mount-0");
  assert.equal(randomPreview(results("disk","absent").matches,""),"");
  assert.equal(results("engine","forest","Blue","scene").items[0].id,"mount-3");
  assert.equal(results("engine","forest","Blue","web").items[0].id,"mount-1");
  assert.equal(results("favorites","","Blue","all","folder-0").total,1);
  assert.deepEqual(results("recent","café","Blue").items.map(x=>x.id),folders.recent);
});
