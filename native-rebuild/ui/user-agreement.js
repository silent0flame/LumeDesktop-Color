import {localizeChinese} from './localization.js';

const release = 'https://github.com/silent0flame/LumeDesktop-Color/releases/tag/0.0.1';
const source = 'https://github.com/silent0flame/LumeDesktop-Color/tree/0.0.1';

export function usageNotice(language) {
  const message = language === 'en' ? [
    'verse 0.0.1 · 2026-12-31',
    'Start verse.exe. By default, settings and local wallpapers are stored under %LOCALAPPDATA%/silent0flame.verse. See OPTIONAL-RUNTIMES.txt for optional components.',
    'This independent build uses open-source code from Lume. Upstream sign-in and automatic updates are unavailable. Use only media you have permission to use. Existing access and payment requirements apply.',
    'Source code is available under GNU AGPL v3. Third-party components keep their own licenses. See LICENSE and THIRD-PARTY.md in the source distribution.',
    'Release', release, 'Source', source,
  ] : [
    'verse 0.0.1 · 2026-12-31',
    '运行 verse.exe。设置与本地壁纸默认保存在 %LOCALAPPDATA%/silent0flame.verse 下。可选组件的导入方式见 OPTIONAL-RUNTIMES.txt。',
    '本版本基于 Lume 开源代码独立发布，未接入上游账号和自动更新服务。请仅使用有权使用的媒体内容，并遵守各平台的授权与付费规定。',
    '源代码按 GNU AGPL 第 3 版提供。第三方组件保留各自的许可，详见源码包中的 LICENSE 与 THIRD-PARTY.md。',
    '发布页', release, '源码', source,
  ];
  return message.map(line=>localizeChinese(line,language)).join('\n\n');
}
