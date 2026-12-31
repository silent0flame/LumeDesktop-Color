import { t } from "./localization.js";

export const modules = [
  {
    id: "taskbar",
    title: "任务栏美化",
    description: "任务栏透明",
    toggle: true,
  },
  {
    id: "icons",
    title: "图标隐藏",
    description: "双击桌面隐藏图标",
    toggle: true,
  },
  {
    id: "minimize",
    title: "macOS 最小化动画",
    description: "窗口流畅缩小",
    toggle: true,
    hidden: true, // Temporarily keep the feature and preferences, but omit its entry.
  },
  {
    id: "dock",
    title: "Dock栏美化",
    description: "启动台与常用应用",
    toggle: true,
  },
  {
    id: "dynamicIsland",
    title: "灵动岛",
    description: "音乐控制、待办、通知与剪贴板",
    toggle: true,
  },
  {
    id: "radial",
    title: "轮盘菜单",
    description: "快速使用截图等桌面工具",
    toggle: true,
    hidden: true, // Temporarily keep the feature and preferences, but omit its entry.
  },
  {
    id: "widgets",
    title: "桌面组件",
    description: "时间、日历、天气、黄历、性能、音乐、音频频谱与图标收纳",
  },
];
export const widgets = [
  {
    id: "clock",
    title: "时间",
    description:
      "在桌面显示时间，提供样式一、样式二、样式三三种样式。",
  },
  {
    id: "calendar",
    title: "日历",
    description: "在桌面显示月视图日历，并高亮今日日期。",
  },
  {
    id: "weather",
    title: "天气",
    description: "在桌面显示当前天气。",
  },
  {id:"todayTodo",title:"待办清单",description:"在桌面管理今日待办，支持勾选、编辑和删除。"},
  { id: "almanac", title: "黄历", description: "在桌面显示农历与每日宜忌。" },
  {
    id: "performance",
    title: "性能",
    description: "在桌面查看 CPU、GPU、内存与网络状态。",
  },
  {
    id: "music",
    title: "桌面音乐",
    description: "在桌面显示 Windows 正在播放的媒体，支持播放、暂停与切歌。",
  },
  {
    id: "spectrum",
    title: "音频频谱",
    description: "跟随电脑正在播放的声音，在桌面显示彩色音频频谱。",
  },
  { id: "pomodoro", title: "番茄钟", description: "用番茄工作法计时：专注、短休息、长休息。" },
  { id: "moments", title: "时光", description: "把自己的照片和视频放在桌面上，多个时轮流显示。" },
  { id: "countdown", title: "倒数日", description: "倒数到一个日子，或从一个日子起正数：节日、生日、纪念日。" },
  {
    id: "notes",
    title: "便签",
    description: "双击桌面便签直接编辑，在设置中统一管理笔记。",
    hidden: true,
  },
  {
    id: "organizer",
    title: "图标收纳",
    description: "在桌面集中收纳快捷方式、文件与文件夹。",
  },
];

const englishItems = {
  todayTodo:["Today’s tasks","Manage today’s tasks on your desktop: complete, edit or delete them."],
  taskbar: ["Taskbar appearance", "Transparent taskbar"],
  icons: ["Icon hiding", "Double-click the desktop to hide icons"],
  minimize: ["macOS minimize animation", "Smooth window minimizing"],
  dock: ["Dock", "Launchpad and favourite apps"],
  dynamicIsland: ["Dynamic Island", "Music controls, to-dos, notifications and clipboard"],
  radial: ["Radial menu", "Quick access to screenshot and desktop tools"],
  widgets: ["Desktop widgets", "Clock, calendar, weather, almanac, performance, music, audio spectrum and icon organizer"],
  notes: ["Notes", "Show a sticky note on your desktop; open it to write and manage Markdown notes."],
  clock: ["Clock", "Display the time on your desktop in three styles: Style 1, Style 2 and Style 3."],
  calendar: ["Calendar", "Display a monthly calendar on your desktop with today highlighted."],
  weather: ["Weather", "Display current weather on your desktop."],
  almanac: ["Almanac", "Display the lunar calendar and daily auspicious and inauspicious activities."],
  performance: ["Performance", "View CPU, GPU, memory and network status on your desktop."],
  music: ["Desktop music", "Show media playing in Windows and control playback from the desktop."],
  pomodoro: ["Tomato timer", "Time your work with focus sessions, short breaks and long breaks."],
  moments: ["Moments", "Put your own photos and videos on the desktop; several take turns."],
  countdown: ["Countdown", "Count down to a day or up from one: a holiday, a birthday, an anniversary."],
  spectrum: ["Audio spectrum", "Show a colourful audio spectrum of whatever your computer is playing."],
  organizer: ["Icon organizer", "Organize shortcuts, files and folders on your desktop."],
};

// Translate only built-in catalog entries. Search and host/user records stay untouched.
export function localizedItem(item) {
  const original = [...modules, ...widgets].find(entry => entry.id === item.id);
  const english = englishItems[item.id];
  if (!original || !english || item.title !== original.title || item.description !== original.description) return item;
  return { ...item, title: t(item.title, english[0]), description: t(item.description, english[1]) };
}

// Static routes only. Search text never becomes a selector or a native command.
export const settingIndex=[
  ['dynamicIsland','home','灵动岛背景叠色','Island background tint','#island-tint-label','动态岛 材质颜色 色调 浓度 透明度 染色 配色 color colour opacity strength'],
  ['dynamicIsland','home','灵动岛材质','Island material','#island-material-label','液态玻璃 磨砂 亚克力 glass acrylic blur'],
  ['dynamicIsland','home','灵动岛外观预览','Island preview','[data-island-sample] summary','收起 展开 preview'],
  ['dynamicIsland','home','灵动岛渐变色','Island gradient','[data-tint-mode="gradient"]','双色 方向 gradient'],
  ['dynamicIsland','home','灵动岛封面取色','Island cover colors','[data-tint-mode="cover"]','音乐 专辑 随歌曲变化 artwork'],
  ['dynamicIsland','details','本地歌词','Local lyrics','#island-local-lyrics','LRC 逐字歌词 灵动岛 歌词目录'],
  ['spectrum','settings','频谱跟随封面','Spectrum cover colors','[data-action="spectrum-followCover"]','专辑封面取色 音乐律动 artwork'],
  ['dynamicIsland','home','灵动岛外观方案','Saved island looks','[data-island-looks] summary','保存 配色 预设 preset'],
  ['dynamicIsland','home','灵动岛显示屏','Island monitor','#island-screen-label','多屏 副屏 显示器 screen display'],
  ['dynamicIsland','home','悬停展开','Expand on hover','.island-expansion','悬停延迟 鼠标 hover delay'],
  ['dynamicIsland','home','灵动岛动画','Island animation','.island-animation','速度 弹动 bounce speed'],
  ['dynamicIsland','settings','播放弹出','Pop up on playback','[data-action="dynamicIsland-autoPopupEnabled"]','播放提示 切歌 视频 media popup'],
  ['dynamicIsland','settings','复制弹出','Pop up on copy','[data-action="dynamicIsland-copyPopupEnabled"]','复制提示 拷贝 clipboard popup'],
  ['dynamicIsland','settings','空闲时隐藏','Hide when idle','[data-action="dynamicIsland-autoHide"]','自动隐藏 auto hide'],
  ['dynamicIsland','settings','显示层级','Display layer','#dynamicIsland-layer','置顶 topmost'],
  ['dynamicIsland','tools','剪贴板历史','Clipboard history','[data-island-tool-key="clipboardEnabled"]','剪切板 复制记录 历史容量'],
  ['dynamicIsland','tools','文件暂存','File stash','[data-island-tool-key="stashEnabled"]','暂存区 file tray'],
  ['dynamicIsland','notifications','消息通知','Message notifications','[data-island-notification-group="messages"]','微信 QQ 消息摘要 wechat'],
  ['dock','dock','Dock 栏位置','Dock position','#dock-edge','边缘 偏移 edge offset'],
  ['dock','dock','图标倒影','Icon reflection','[data-action="dock-reflection"]','倒影透明度 mirror'],
  ['dock','settings','Dock 材质','Dock material','#dock-material','透明 玻璃 磨砂 亚克力 glass acrylic'],
  ['dock','settings','启动台','Launchpad','[data-action="dock-launchpad-enabled"]','应用启动器 launcher'],
  ['dock','settings','唤出快捷键','Summon shortcut','[data-action="dock-summon-enabled"]','热键 hotkey'],
  ['applicationSettings','general','开机启动','Startup','[data-setting="autostart"]','自启 自动启动 autostart login'],
  ['applicationSettings','general','界面缩放','Interface scale','[data-settings-text="interfaceScale"]','缩放比例 dpi zoom'],
  ['applicationSettings','general','语言','Language','[data-settings-text="language"]','中文 英文 English'],
  ['applicationSettings','general','用户数据目录','Data folder','[data-settings-text="dataFolder"]','迁移 配置路径 migrate directory'],
  ['applicationSettings','general','壁纸下载目录','Wallpaper folder','[data-settings-text="wallpaperFolder"]','下载路径 download path'],
  ['applicationSettings','performance','壁纸性能设置','Wallpaper performance','[data-settings-text="performance"]','暂停 全屏 省电 节能 电池 远程桌面 pause fullscreen battery power saver'],
  ['applicationSettings','support','诊断报告','Diagnostic report','[data-settings-text="support"]','日志 反馈 自检 log support'],
  ['labs','','实验室','Labs','.beauty-heading','实验性功能 experimental'],
  ['desktopBeauty','','统一外观','Unified appearance','[data-studio]','统一桌面美化 统一配色 批量应用 主题色 全局材质 桌面风格 desktop style palette'],
  ['desktopBeauty','','跟随壁纸取色','Match wallpaper','[data-wallpaper-accent]','壁纸联动 自动联动 壁纸颜色 wallpaper color sync'],
  ['desktopBeauty','','桌面主题','Desktop themes','[data-themes]','保存主题 切换主题 导入主题 导出主题 JSON'],
].map(([view,tab,zh,en,selector,aliases])=>({view,tab,zh,en,selector,aliases}));

const normalize=value=>value.normalize('NFKC').toLowerCase().replace(/[\s_-]+/g,'');
export function searchBuiltins(query){
  const words=query.trim().toLowerCase().split(/\s+/).map(normalize).filter(Boolean);
  if(!words.length)return [];
  const matches=(labels,terms=words)=>terms.every(word=>labels.some(label=>normalize(label).includes(word)));
  const items=[...modules,...widgets].filter(item=>!item.hidden);
  const cards=items.filter(item=>{
    const localized=localizedItem(item);
    return matches([item.title,item.description,localized.title,localized.description,...(englishItems[item.id]||[])]);
  });
  const settings=settingIndex.filter(entry=>{
    const owner=items.find(item=>item.id===entry.view);
    const scope=owner?[owner.title,localizedItem(owner).title,englishItems[owner.id][0]]:entry.view==='labs'?[]:['设置','settings'];
    const labels=[entry.zh,entry.en,t(entry.zh,entry.en),...entry.aliases.split(' ')];
    const terms=words.map(word=>{
      const prefix=scope.map(normalize).find(name=>word.startsWith(name));
      return prefix?word.slice(prefix.length):word;
    }).filter(Boolean);
    return terms.length>0&&(matches(labels,terms)||matches(labels));
  });
  // Exact names outrank mentions in descriptions, e.g. Weather before Desktop widgets.
  const rank=item=>{
    const titles=item.view?[item.zh,item.en,t(item.zh,item.en)]:[item.title,localizedItem(item).title,englishItems[item.id]?.[0]||''];
    if(titles.some(title=>normalize(title)===words.join('')))return 0;
    return matches(titles)?1:2;
  };
  return [...cards,...settings].sort((a,b)=>rank(a)-rank(b));
}
