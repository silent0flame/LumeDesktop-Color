// Tags live in this WebView profile. Never persist catalog rows, preview URLs,
// or paths. Missing IDs stay associated while a folder is disconnected.
const storageKey="lume.wallpaper.tags.v1";
const validId=id=>typeof id==="string"&&/^mount-[0-9]{1,20}$/.test(id);
const tagName=value=>typeof value==="string"?value.trim().normalize("NFC"):"";
const validName=name=>name.length<=32&&/[^\s\p{Cf}]/u.test(name)&&
  !/[\p{Cc}\p{Cs}\p{Bidi_Control}\\/:]/u.test(name);

function validated(rows) {
  if(!Array.isArray(rows)||rows.length>64)return null;
  const names=new Set(),tags=[];
  let assignments=0;
  for(const row of rows) {
    const name=tagName(row?.name),key=name.toLowerCase();
    if(!validName(name)||names.has(key)||!Array.isArray(row.ids)||
      (assignments+=row.ids.length)>16384||!row.ids.every(validId))return null;
    names.add(key);
    tags.push({name,ids:[...new Set(row.ids)]});
  }
  return tags;
}

export function readTags() {
  try {
    const raw=globalThis.localStorage?.getItem(storageKey);
    return raw&&raw.length<=600000?validated(JSON.parse(raw))||[]:[];
  }catch{return [];}
}

export function saveTags(rows) {
  try {
    const tags=validated(rows);
    if(!tags)return false;
    globalThis.localStorage.setItem(storageKey,JSON.stringify(tags));
    return true;
  }catch{return false;}
}

export function editTags(tags,action,name,value) {
  if(action==="newTag") {
    return validated([...tags,{name,ids:value?[value]:[]}]);
  }
  const index=tags.findIndex(tag=>tag.name===name);
  if(index<0)return null;
  const next=tags.slice(),{ids}=tags[index];
  if(action==="renameTag")next[index]={name:value,ids};
  else if(action==="deleteTag")next.splice(index,1);
  else if(action==="toggleTag"&&validId(value))
    next[index]={name,ids:ids.includes(value)?ids.filter(id=>id!==value):[...ids,value]};
  else return null;
  return validated(next);
}

const indices=new WeakMap();
export function tagIndex(tags) {
  if(indices.has(tags))return indices.get(tags);
  const index=new Map();
  for(const {name,ids} of tags)for(const id of ids) {
    if(!index.has(id))index.set(id,[]);
    index.get(id).push(name);
  }
  indices.set(tags,index);
  return index;
}

export function randomPreview(items,previous,random=Math.random) {
  const choices=items.length>1?items.filter(item=>item.id!==previous):items;
  return choices[Math.floor(random()*choices.length)]?.id||"";
}
