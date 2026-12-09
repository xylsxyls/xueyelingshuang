# -*- coding: utf-8 -*-
"""Build the bilingual, crawlable website. Python 3.6+, standard library only."""
import argparse
import hashlib
import html
import json
import re
import shutil
import tempfile
from pathlib import Path
from urllib.parse import urlparse, quote

ROOT = Path(__file__).resolve().parent
CACHE = ROOT / 'cache'
CONFIG = {}
RELEASES = {}


def esc(value):
    return html.escape(str(value), quote=True)


def icon(name, cls=''):
    return '<svg class="icon {}" aria-hidden="true"><use href="#i-{}"></use></svg>'.format(cls, name)


ICONS = '''<svg xmlns="http://www.w3.org/2000/svg" class="svg-defs" aria-hidden="true"><defs>
<symbol id="i-arrow" viewBox="0 0 24 24"><path d="M5 12h14m-6-6 6 6-6 6"/></symbol>
<symbol id="i-download" viewBox="0 0 24 24"><path d="M12 3v12m-5-5 5 5 5-5M4 16v5h16v-5"/></symbol>
<symbol id="i-play" viewBox="0 0 24 24"><path d="m8 5 11 7-11 7Z"/></symbol>
<symbol id="i-pause" viewBox="0 0 24 24"><path d="M8 5v14M16 5v14"/></symbol>
<symbol id="i-loop" viewBox="0 0 24 24"><path d="M20 8H7a4 4 0 0 0 0 8m-3 0h13a4 4 0 0 0 0-8M17 5l3 3-3 3M7 13l-3 3 3 3"/></symbol>
<symbol id="i-expand" viewBox="0 0 24 24"><path d="M8 3H3v5m13-5h5v5M3 16v5h5m13-5v5h-5"/></symbol>
<symbol id="i-mic" viewBox="0 0 24 24"><rect x="9" y="2" width="6" height="13" rx="3"/><path d="M5 10v2a7 7 0 0 0 14 0v-2M12 19v3m-4 0h8"/></symbol>
<symbol id="i-globe" viewBox="0 0 24 24"><circle cx="12" cy="12" r="9"/><ellipse cx="12" cy="12" rx="4" ry="9"/><path d="M3 12h18"/></symbol>
<symbol id="i-windows" viewBox="0 0 24 24"><path d="m2 4 9-1v8H2Zm11-1 9-1v9h-9ZM2 13h9v8l-9-1Zm11 0h9v9l-9-1Z" fill="currentColor" stroke="none"/></symbol>
<symbol id="i-macos" viewBox="0 0 24 24"><path d="M16 2c-2 0-4 2-4 4 2 0 4-2 4-4Zm4 15c-1 3-3 5-4 5s-2-1-4-1-3 1-4 1c-3 0-6-6-6-10 0-4 4-6 6-6 1 0 3 1 4 1s3-1 5-1c2 0 3 1 4 2-4 2-4 7-1 9Z" fill="currentColor" stroke="none"/></symbol>
<symbol id="i-linux" viewBox="0 0 24 24"><path d="M8 7c0-6 8-6 8 0v3c1 2 4 5 3 8H5c-1-3 2-6 3-8Z"/><ellipse cx="12" cy="14" rx="4" ry="5"/><path d="m9 8 3 2 3-2M5 18l-3 3h8v-3m9 0 3 3h-8v-3"/><path d="M10 6h.01M14 6h.01" stroke-width="2.5"/></symbol>
<symbol id="i-check" viewBox="0 0 24 24"><path d="m5 12 5 5L20 7"/></symbol>
<symbol id="i-copy" viewBox="0 0 24 24"><rect x="8" y="8" width="12" height="13" rx="2"/><path d="M16 8V3H3v13h5"/></symbol>
</defs></svg>'''


def words(en):
    zh = {
        'lang': 'zh-CN', 'skip': '跳转到正文', 'product': '产品功能', 'download': '下载中心', 'guide': '使用指南', 'privacy': '网站隐私', 'cta': '获取 LumaPlayer',
        'tag': 'PLAY. EXPLORE. REPEAT.', 'hero1': '每一帧，', 'hero2': '都值得沉浸。',
        'intro': '从一次专注观看，到一段反复练习。流光播放器，让播放、循环与声音探索，自然发生。',
        'herocta': '选择你的版本', 'explore': '探索产品功能', 'platforms': '为桌面而生',
        'demo': '产品交互示意 · 非实际播放画面', 'play': '播放示意动效', 'pause': '暂停示意动效', 'scene': '星环之间', 'sceneSub': 'BETWEEN THE RINGS',
        'loop': 'AB 循环', 'loopSub': '精彩片段，反复回味', 'speed': '随心调速', 'speedSub': '找到自己的观看节奏',
        'section1': '让观看，回归专注。', 'section1sub': '把常用操作留在手边，把更多空间还给画面。',
        'feature1': '这一段，值得再看一遍。', 'feature1sub': '设置 A、B 两个时间点，循环播放选中的片段。练习一段台词、拆解一个动作，或只是重温喜欢的瞬间。',
        'feature2': '你的节奏，你来掌握。', 'feature2sub': '调整播放速度，拖动平移画面，滚轮缩放细节。用熟悉的键盘操作，找到舒服的观看方式。',
        'feature3': '不止于听，也可以唱。', 'feature3sub': '探索伴奏分离、麦克风与录音功能。从播放一首歌，到尝试自己的声音。',
        'featurelink': '了解操作方式', 'precision': '在细节里，找到更多。', 'precisionSub': '选择一个功能，体验操作示意。实际界面和效果以客户端为准。',
        'tab1': '片段循环', 'tab2': '播放节奏', 'tab3': '画面缩放', 'slider': '调整示意进度',
        'tabTitle1': '留住值得琢磨的片段', 'tabText1': '在进度条上设置 A / B 点，选中区间循环播放；端点还可以逐帧微调。',
        'tabTitle2': '跟上每一种节奏', 'tabText2': '使用 Ctrl + ↑ / ↓ 调整倍速，让观看与练习保持适合自己的速度。',
        'tabTitle3': '把目光放在细节上', 'tabText3': '滚轮缩放、拖动平移；Ctrl + 滚轮精细调整，双击画面切换全屏。',
        'downloadTitle': '你的桌面，流光即刻。', 'downloadSub': '选择适合你的操作系统。每个平台的安装包独立发布，以这里的发布状态为准。',
        'windowsDesc': '熟悉的桌面，全新的观看节奏。', 'macosDesc': '为你的 Mac，留一段沉浸时光。', 'linuxDesc': '在开放的桌面，探索更多可能。',
        'soon': '准备发布', 'ready': '可下载', 'unavailable': '安装包尚未发布', 'get': '下载安装包', 'allDownloads': '版本与安装说明',
        'downloadPageTitle': '让下一次播放，\n从这里开始。', 'downloadPageSub': 'Windows、macOS 与 Linux 安装包集中发布。选择操作系统，查看对应架构、文件信息与安装指南。',
        'recommend': '已根据当前设备突出显示对应平台', 'recommended': '当前设备', 'downloadInfo': '下载前，先了解这些',
        'hash': 'SHA-256 校验值', 'copy': '复制校验值', 'copied': '已复制', 'copyFail': '请选中校验值手动复制', 'size': '文件大小', 'version': '版本', 'released': '发布日期',
        'pendingInfo': '此平台的正式安装包正在准备中，发布后将在本页提供下载。',
        'supportTitle': '从安装，到第一次播放。', 'supportSub': '无需复杂操作，让常用功能触手可及。',
        'step1': '选择版本', 'step1text': '在下载中心确认系统、架构和安装包发布状态。', 'step2': '安装并打开', 'step2text': '按对应系统的安装说明，完成安装后启动流光播放器。',
        'step3': '加载你的影片', 'step3text': '点击文件夹或中央加号选择视频，开始播放。',
        'faq': '你可能还想知道', 'faq1': '支持哪些操作系统？', 'faq1a': '官网设有 Windows、macOS、Linux 三个平台的下载入口。平台支持与安装要求取决于对应安装包；未发布的平台会明确显示“准备发布”。',
        'faq2': '如何使用 AB 循环？', 'faq2a': '在播放器进度条上右键设置 A 点和 B 点。把鼠标移到端点，使用左右方向键可以逐帧调整。具体操作见使用指南。',
        'faq3': '如何确认下载文件完整？', 'faq3a': '已发布的安装包会显示文件大小与 SHA-256。下载后计算本地文件的 SHA-256，与网页提供的值比较。计算命令见下载中心。',
        'faq4': '官网可以在线播放视频吗？', 'faq4a': '本网站用于介绍与下载桌面客户端。页面中的播放器是交互示意；请安装客户端后打开自己的媒体文件。',
        'lastTitle': '下一帧，由你开启。', 'lastSub': '给喜欢的画面，多一点时间。', 'footerText': '让每一次播放，都有回响。', 'footerLabel': '桌面媒体播放器', 'top': '回到顶部',
        'guideTitle': '把播放，掌握在手中。', 'guideSub': '从第一段影片，到更细致的操作。以下说明根据当前客户端的帮助信息整理。',
        'shortcut': '键盘与鼠标快捷操作', 'action': '操作', 'key': '快捷方式', 'privacyTitle': '网站隐私说明', 'privacySub': '了解这个下载网站如何处理信息。',
        'notfound': '这一帧，暂时不在这里。', 'notfoundSub': '页面可能已移动，回到首页继续探索。', 'home': '返回首页',
    }
    eng = {
        'lang': 'en', 'skip': 'Skip to content', 'product': 'Features', 'download': 'Downloads', 'guide': 'Getting started', 'privacy': 'Website privacy', 'cta': 'Get LumaPlayer',
        'tag': 'PLAY. EXPLORE. REPEAT.', 'hero1': 'Every frame.', 'hero2': 'Fully felt.',
        'intro': 'A moment to watch. A passage to practice. Make room for playback, repeat listening, and a little sound exploration.',
        'herocta': 'Find your download', 'explore': 'Explore the features', 'platforms': 'MADE FOR YOUR DESKTOP',
        'demo': 'Interactive illustration · not actual video playback', 'play': 'Play illustration', 'pause': 'Pause illustration', 'scene': 'Between the rings', 'sceneSub': 'A MOMENT IN ORBIT',
        'loop': 'A–B repeat', 'loopSub': 'A moment worth revisiting', 'speed': 'Your own pace', 'speedSub': 'Find your viewing rhythm',
        'section1': 'More room for the moment.', 'section1sub': 'Keep everyday controls close, and let the picture take the lead.',
        'feature1': 'That part. One more time.', 'feature1sub': 'Set A and B points to repeat a passage. Practice a line, study a movement, or revisit a favorite moment.',
        'feature2': 'Find a pace that feels right.', 'feature2sub': 'Change playback speed, drag to pan, and scroll to zoom. Familiar keyboard controls keep you in the flow.',
        'feature3': 'From listening to singing.', 'feature3sub': 'Explore backing track separation, microphone controls, and recording. Play a song, then try your own voice.',
        'featurelink': 'See how it works', 'precision': 'A closer look at the details.', 'precisionSub': 'Choose a feature to explore the illustration. The desktop app determines actual appearance and behavior.',
        'tab1': 'A–B repeat', 'tab2': 'Playback speed', 'tab3': 'Pan & zoom', 'slider': 'Adjust illustration progress',
        'tabTitle1': 'Stay with the part that matters', 'tabText1': 'Set A and B on the timeline to repeat a passage. Fine-tune an endpoint one frame at a time.',
        'tabTitle2': 'Set your own rhythm', 'tabText2': 'Use Ctrl + Up / Down to change playback speed and find a comfortable pace for watching or practice.',
        'tabTitle3': 'Bring the details closer', 'tabText3': 'Scroll to zoom and drag to pan. Hold Ctrl for finer zoom steps, or double-click the picture for fullscreen.',
        'downloadTitle': 'A new moment for your desktop.', 'downloadSub': 'Choose your operating system. Packages are released independently; check the current status below.',
        'windowsDesc': 'A familiar desktop. A fresh viewing rhythm.', 'macosDesc': 'Make room for an immersive moment on Mac.', 'linuxDesc': 'An open desktop. More room to explore.',
        'soon': 'Coming soon', 'ready': 'Available', 'unavailable': 'Package not released yet', 'get': 'Download installer', 'allDownloads': 'Versions & installation',
        'downloadPageTitle': 'Your next playback\nstarts here.', 'downloadPageSub': 'One place for Windows, macOS, and Linux downloads. Check the release status, architecture, and installation instructions for your system.',
        'recommend': 'The platform matching this device is highlighted', 'recommended': 'This device', 'downloadInfo': 'A few things before you download',
        'hash': 'SHA-256 checksum', 'copy': 'Copy checksum', 'copied': 'Copied', 'copyFail': 'Select the checksum to copy it manually', 'size': 'File size', 'version': 'Version', 'released': 'Released',
        'pendingInfo': 'The official package for this platform is being prepared. Download links will appear here after release.',
        'supportTitle': 'From download to the first frame.', 'supportSub': 'A few simple steps to get you started.', 'step1': 'Choose a version', 'step1text': 'Check your system, architecture, and the package release status.',
        'step2': 'Install and open', 'step2text': 'Follow the instructions for your operating system, then open LumaPlayer.', 'step3': 'Open your video', 'step3text': 'Click the folder or the central plus button to choose a video and start playback.',
        'faq': 'A few good questions.', 'faq1': 'Which operating systems are supported?', 'faq1a': 'This website has download sections for Windows, macOS, and Linux. Support and requirements depend on each published package. Unreleased platforms are marked as coming soon.',
        'faq2': 'How does A–B repeat work?', 'faq2a': 'Right-click the timeline to set A and B points. Hover over an endpoint and use the Left / Right arrow keys to adjust it frame by frame. See the getting started guide for details.',
        'faq3': 'How can I verify a download?', 'faq3a': 'Published packages include their file size and SHA-256 checksum. Calculate the checksum of your downloaded file and compare the values. Commands are provided on the downloads page.',
        'faq4': 'Can I play videos on this website?', 'faq4a': 'This website introduces and distributes the desktop app. The player shown here is an interactive illustration. Install the app to open your own media files.',
        'lastTitle': 'The next frame is yours.', 'lastSub': 'Give the moments you love a little more time.', 'footerText': 'Make every playback a moment.', 'footerLabel': 'DESKTOP MEDIA PLAYER', 'top': 'Back to top',
        'guideTitle': 'Make playback your own.', 'guideSub': 'From opening your first video to finer controls. These instructions are based on the current desktop app’s help information.',
        'shortcut': 'Keyboard & mouse controls', 'action': 'Action', 'key': 'Shortcut', 'privacyTitle': 'Website privacy', 'privacySub': 'How this download website handles information.',
        'notfound': 'This frame is out of view.', 'notfoundSub': 'The page may have moved. Head home to keep exploring.', 'home': 'Back to home',
    }
    return eng if en else zh


def address(en, page='home'):
    return ('en/' if en else '') + ('' if page == 'home' else page + '/') + 'index.html'


def link(current, target):
    import posixpath
    if current == '404.html':
        return '/' + target
    return posixpath.relpath(target, posixpath.dirname(current) or '.')


def asset(current, name):
    return link(current, 'assets/' + name)


def brand(current):
    return '<span class="brand-mark"><img src="{}" alt="" width="38" height="38"></span><span>Luma<span class="brand-light">Player</span></span>'.format(asset(current, 'logo.png'))


def cards(en, current, detailed=False):
    t = words(en)
    items = []
    for key, title, sub in [('windows', 'Windows', 'WINDOWS DESKTOP'), ('macos', 'macOS', 'MAC DESKTOP'), ('linux', 'Linux', 'LINUX DESKTOP')]:
        releases = RELEASES[key]
        status = t['ready'] if releases else t['soon']
        content = ''
        if not releases:
            content = '<p class="package-pending">{}</p><button class="button button-unavailable" disabled>{}</button>'.format(t['pendingInfo'], t['unavailable'])
        for n, item in enumerate(releases):
            href = item['url'] or link(current, 'packages/' + quote(item['file']))
            attrs = ' download="{}"'.format(esc(item['file'])) if not item['url'] else ' rel="noopener"'
            content += '<div class="package"><p class="package-label">{}</p><a class="button button-download" href="{}"{}>{} {}</a><p class="package-meta">v{} · {} MB</p>'.format(esc(item['label']), esc(href), attrs, icon('download'), t['get'], esc(item.get('version', CONFIG['version'])), '{:.1f}'.format(item['size_bytes'] / 1048576))
            if detailed:
                content += '<p class="file-name">{}</p><details class="checksum"><summary>{}</summary><code id="hash-{}-{}">{}</code><button type="button" class="copy-button" data-copy="hash-{}-{}" data-copied="{}">{} {}</button></details>'.format(esc(item['file']), t['hash'], key, n, item['sha256'], key, n, t['copied'], icon('copy'), t['copy'])
            content += '</div>'
        req = ('Windows 10 / 11 · x64' if key == 'windows' and releases else ('Requirements will be listed with the package.' if en else '系统与架构要求随安装包一同公布。'))
        items.append('<article class="platform-card" id="{}" data-platform="{}"><div class="platform-card-top">{}<span class="status {}">{}</span></div><p class="micro-label">{}</p><h3>{}</h3><p class="platform-desc">{}</p><p class="platform-requirements">{}</p>{}</article>'.format(key, key, icon(key, 'platform-icon'), 'available' if releases else '', status, sub, title, t[key + 'Desc'], req, content))
    return '<div class="platform-grid">' + ''.join(items) + '</div>'


def faq(en):
    t = words(en)
    return '<section class="section faq-section" id="faq"><div><p class="eyebrow">GOOD TO KNOW</p><h2>{}</h2></div><div class="faq-list">{}</div></section>'.format(t['faq'], ''.join('<details{}><summary>{}<span aria-hidden="true">+</span></summary><p>{}</p></details>'.format(' open' if i == 1 else '', t['faq' + str(i)], t['faq' + str(i) + 'a']) for i in range(1, 5)))


def home(en, current):
    t = words(en)
    download = link(current, address(en, 'downloads'))
    guide = link(current, address(en, 'guide'))
    bars = ''.join('<i style="--h:{}%;--d:{}ms"></i>'.format(18 + ((i * 37 + 13) % 76), i * 57) for i in range(38))
    return '''<section class="hero section">
<div class="hero-copy"><p class="eyebrow"><span class="live-dot"></span> {tag}</p><h1>{hero1}<br><span>{hero2}</span></h1><p class="hero-intro">{intro}</p><div class="hero-actions"><a class="button button-primary" href="{download}">{downloadIcon} {herocta}</a><a class="text-link" href="#features">{explore} {arrow}</a></div><div class="hero-platforms"><span>{platforms}</span><span>{win} Windows</span><span>{mac} macOS</span><span>{linux} Linux</span></div></div>
<div class="hero-visual"><div class="orbit-line orbit-line-one"></div><div class="orbit-line orbit-line-two"></div><span class="coordinate coordinate-top">35° 41′ N &nbsp; / &nbsp; 139° 41′ E</span><div class="player-window"><div class="player-title"><span><img src="{logo}" alt="" width="19" height="19"> LumaPlayer</span><span class="window-dots" aria-hidden="true">— &nbsp; □ &nbsp; ×</span></div><div class="player-scene"><img src="{orbit}" width="1200" height="760" alt="{scene}" fetchpriority="high"><div class="scene-label"><span>01 / EXPLORATION</span><strong>{scene}</strong><small>{sceneSub}</small></div><span class="scene-corner" aria-hidden="true">✦</span></div><div class="player-controls"><div class="player-timeline"><span>A</span><i></i><span>B</span></div><div class="controls-row"><button class="demo-play icon-button" aria-label="{play}" aria-pressed="false" data-play="{play}" data-pause="{pause}">{playIcon}</button><span class="demo-time">00:24</span><span class="time-end">/ 02:18</span><span class="controls-spacer"></span><span class="control-loop">{loopIcon} A–B</span><span>1.0×</span>{expand}</div></div></div><div class="floating-note note-loop">{loopIcon}<span><strong>{loop}</strong><small>{loopSub}</small></span><span class="note-dot"></span></div><div class="floating-note note-speed"><span class="speed-number">1.25<span>×</span></span><span><strong>{speed}</strong><small>{speedSub}</small></span></div><p class="demo-caption">{demo}</p><span class="coordinate coordinate-bottom">LUMA / VISUAL EXPERIENCE — 001</span></div>
</section>
<div class="capability-strip"><div class="section"><span>DESIGNED FOR THE MOMENT</span><p>{loopIcon} {loop}</p><p>{playIcon} {speed}</p><p>{expand} {tab3}</p><p>{mic} {feature3short}</p></div></div>
<section class="section feature-section" id="features"><div class="section-heading"><div><p class="eyebrow">THE WAY YOU PLAY</p><h2>{section1}</h2></div><p>{section1sub}</p></div><div class="feature-grid"><article class="feature-card feature-loop"><span class="feature-number">01 / REPEAT</span><div class="loop-art" aria-hidden="true"><div class="waveform">{bars}</div><span class="loop-marker marker-a">A</span><span class="loop-marker marker-b">B</span><div class="loop-selection"></div><span class="loop-time">00:24 — 00:48</span></div><h3>{feature1}</h3><p>{feature1sub}</p><a class="text-link" href="{guide}#repeat">{featurelink} {arrow}</a></article><article class="feature-card feature-pace"><span class="feature-number">02 / CONTROL</span><div class="pace-art" aria-hidden="true"><span>0.5×</span><strong>1.25<span>×</span></strong><span>2.0×</span><div class="pace-ticks"></div></div><h3>{feature2}</h3><p>{feature2sub}</p><a class="text-link" href="{guide}#controls">{featurelink} {arrow}</a></article></div><article class="sound-feature"><div class="sound-icon">{mic}</div><div><span class="feature-number">03 / EXPLORE SOUND</span><h3>{feature3}</h3><p>{feature3sub}</p></div><div class="sound-wave" aria-hidden="true">{bars}</div><a class="circle-link" href="{guide}#sound" aria-label="{featurelink}">{arrow}</a></article></section>
<section class="section precision-section"><div class="precision-copy"><p class="eyebrow">A LITTLE MORE CONTROL</p><h2>{precision}</h2><p>{precisionSub}</p><div class="demo-tabs" role="tablist" aria-label="{product}"><button id="tab-repeat" role="tab" aria-selected="true" aria-controls="feature-panel" data-demo="0">{loopIcon} {tab1}</button><button id="tab-speed" role="tab" aria-selected="false" aria-controls="feature-panel" tabindex="-1" data-demo="1">{playIcon} {tab2}</button><button id="tab-zoom" role="tab" aria-selected="false" aria-controls="feature-panel" tabindex="-1" data-demo="2">{expand} {tab3}</button></div></div><div class="detail-demo" id="feature-panel" role="tabpanel" aria-labelledby="tab-repeat" tabindex="0"><div class="detail-stage"><img src="{orbit}" alt="{scene}" loading="lazy" width="1200" height="760"><span class="detail-value">A — B</span><span class="detail-crosshair" aria-hidden="true"></span></div><div class="detail-info"><p class="micro-label">INTERACTIVE PREVIEW</p><h3 class="detail-title">{tabTitle1}</h3><p class="detail-description">{tabText1}</p><label class="range-label"><span>{slider}</span><output id="range-value">35%</output><input type="range" id="demo-range" min="0" max="100" value="35" aria-label="{slider}"></label></div></div></section>
<section class="download-section" id="downloads"><div class="section"><div class="section-heading centered"><p class="eyebrow">PICK YOUR PLATFORM</p><h2>{downloadTitle}</h2><p>{downloadSub}</p></div>{cards}<a class="text-link download-more" href="{download}">{allDownloads} {arrow}</a></div></section>
<section class="section start-section"><div class="section-heading"><div><p class="eyebrow">THREE SIMPLE STEPS</p><h2>{supportTitle}</h2></div><p>{supportSub}</p></div><div class="steps">{steps}</div></section>{faq}<section class="section final-cta"><div class="cta-orbit" aria-hidden="true"></div><p class="eyebrow">YOUR NEXT MOMENT</p><h2>{lastTitle}</h2><p>{lastSub}</p><a class="button button-primary" href="{download}">{downloadIcon} {cta}</a></section>'''.format(
        **dict(t, download=download, guide=guide, cards=cards(en, current), logo=asset(current, 'logo.png'), orbit=asset(current, 'orbit.svg'), bars=bars,
               arrow=icon('arrow'), win=icon('windows'), mac=icon('macos'), linux=icon('linux'), loopIcon=icon('loop'), playIcon=icon('play'), expand=icon('expand'), mic=icon('mic'), downloadIcon=icon('download'),
               feature3short='伴奏与录音' if not en else 'Backing & recording', steps=''.join('<article><span>0{}</span><h3>{}</h3><p>{}</p></article>'.format(i, t['step' + str(i)], t['step' + str(i) + 'text']) for i in range(1, 4)), faq=faq(en)))


def downloads(en, current):
    t = words(en)
    guide = link(current, address(en, 'guide'))
    checks = ('<h3>Verify your download</h3><p>Compare the output of the command below with the SHA-256 listed for your installer. Replace the sample filename with the actual downloaded file.</p>' if en else '<h3>校验下载文件</h3><p>将以下命令中的文件名替换为实际下载的安装包，计算结果应与安装包对应的 SHA-256 完全一致。</p>')
    notes = ('<h3>Install the right package</h3><p>Check both the operating system and CPU architecture. The Windows x64 installer requires Windows 10 or 11 on an Intel or AMD 64-bit processor. It does not support ARM64 Windows. macOS and Linux requirements will be published with their packages.</p><h3>Unreleased platforms</h3><p>A disabled button means a package has not been released. A desktop executable by itself is not a complete installer.</p>' if en else '<h3>选择正确的系统与架构</h3><p>Windows x64 安装包适用于 Intel / AMD 64 位处理器上的 Windows 10 / 11，不支持 ARM64 Windows。macOS 和 Linux 的系统与架构要求将在对应安装包发布时公布。</p><h3>为什么有些按钮无法点击？</h3><p>“准备发布”表示该平台尚未提供正式安装包。单独的程序文件不等于包含完整运行依赖的安装包。</p>')
    return '<section class="section page-hero"><p class="eyebrow">THE DOWNLOAD CENTER</p><h1>{}</h1><p>{}</p><p class="device-note" hidden>{} {}</p></section><section class="section downloads-page">{}</section><section class="section download-notes"><div><p class="eyebrow">BEFORE YOU PLAY</p><h2>{}</h2><a class="text-link" href="{}">{} {}</a></div><div class="prose">{}{}<div class="command"><span>Windows · PowerShell</span><pre><code>Get-FileHash .\\LumaPlayer-Setup.exe -Algorithm SHA256</code></pre></div><div class="command"><span>macOS</span><pre><code>shasum -a 256 LumaPlayer.dmg</code></pre></div><div class="command"><span>Linux</span><pre><code>sha256sum LumaPlayer.deb</code></pre></div></div></section>{}'.format(t['downloadPageTitle'].replace('\n', '<br>'), t['downloadPageSub'], icon('check'), t['recommend'], cards(en, current, True), t['downloadInfo'], guide, t['guide'], icon('arrow'), notes, checks, faq(en))


def guide(en, current):
    t = words(en)
    dl = link(current, address(en, 'downloads'))
    if en:
        body = '<h2 id="install">01 / Install & open</h2><p>Visit the <a href="' + dl + '">downloads page</a>, check the release status, and choose a package for your system and architecture. For Windows, open the installer and follow the prompts. Installation is per user and the desktop shortcut is optional. macOS and Linux instructions will be added with their packages.</p><h2 id="open">02 / Your first video</h2><p>Click the folder button or the central plus sign to open a video. Press Space to play or pause, click or drag the timeline to seek, and double-click the picture to enter or leave fullscreen.</p><h2 id="repeat">03 / A–B repeat</h2><p>Right-click the timeline to set A and B points. Playback repeats inside the selected interval. Hover over an endpoint and press Left / Right to adjust it one frame at a time. If you manually seek beyond B, playback proceeds normally; it resumes repeating when you return to the interval.</p><h2 id="controls">04 / Speed, pan & zoom</h2><p>Press Ctrl + Up / Down to adjust playback speed. Drag the picture to pan, scroll to zoom, or hold Ctrl while scrolling for finer zoom steps. Reset restores centering, zoom, and playback speed while preserving A/B points, playback position, and play/pause state.</p><h2 id="sound">05 / Sound exploration</h2><p>The app includes backing track separation, microphone controls, and recording features. Available devices and performance depend on your hardware and the desktop app. The Windows installer places third-party notices and library replacement instructions in the licenses folder next to the player.</p>'
        rows = [('Play / pause', 'Space'), ('Seek backward / forward', '← / →'), ('Change playback speed', 'Ctrl + ↑ / ↓'), ('Set A / B points', 'Right-click timeline'), ('Adjust A / B by one frame', 'Hover endpoint + ← / →'), ('Zoom / fine zoom', 'Scroll / Ctrl + Scroll'), ('Pan', 'Drag picture'), ('Toggle fullscreen', 'Double-click picture')]
    else:
        body = '<h2 id="install">01 / 安装与启动</h2><p>前往<a href="' + dl + '">下载中心</a>，确认安装包发布状态，选择对应系统和处理器架构的版本。Windows 用户打开安装包后，按向导完成安装；程序按当前用户安装，桌面快捷方式可选。macOS / Linux 安装说明随对应安装包发布后补充。</p><h2 id="open">02 / 打开第一段影片</h2><p>点击文件夹按钮或画面中央的加号选择视频。空格键切换播放与暂停，点击或拖动进度条跳转，双击画面进入或退出全屏。</p><h2 id="repeat">03 / AB 循环</h2><p>右键点击进度条设置 A 点与 B 点，选中的区间会循环播放。将鼠标移到端点，按左右方向键可逐帧微调。手动跳出 B 点后正常播放，回到区间内后恢复循环。</p><h2 id="controls">04 / 倍速、平移与缩放</h2><p>Ctrl + 上下方向键调整倍速。拖动画面进行平移，滚轮缩放，Ctrl + 滚轮精细调整。点击重置会恢复居中、缩放和倍速，同时保留 AB 点、当前播放进度和播放状态。</p><h2 id="sound">05 / 声音探索</h2><p>客户端包含伴奏分离、麦克风控制与录音相关功能。可用设备与处理表现取决于硬件和客户端。Windows 安装后，可在播放器同级的 licenses 目录查看第三方组件许可和库替换说明。</p>'
        rows = [('播放 / 暂停', '空格'), ('后退 / 前进', '← / →'), ('调整倍速', 'Ctrl + ↑ / ↓'), ('设置 A / B 点', '右键进度条'), ('逐帧调整 A / B 端点', '悬停端点 + ← / →'), ('缩放 / 精细缩放', '滚轮 / Ctrl + 滚轮'), ('平移画面', '拖动画面'), ('全屏切换', '双击画面')]
    table = '<h2 id="shortcuts">{}</h2><div class="table-scroll"><table><thead><tr><th>{}</th><th>{}</th></tr></thead><tbody>{}</tbody></table></div>'.format(t['shortcut'], t['action'], t['key'], ''.join('<tr><td>{}</td><td><kbd>{}</kbd></td></tr>'.format(*r) for r in rows))
    return '<section class="section page-hero"><p class="eyebrow">GET INTO THE FLOW</p><h1>{}</h1><p>{}</p></section><section class="section article-layout"><aside><p class="micro-label">LUMAPLAYER / GUIDE</p><a href="#install">01 / {}</a><a href="#open">02 / {}</a><a href="#repeat">03 / {}</a><a href="#controls">04 / {}</a><a href="#sound">05 / {}</a><a href="#shortcuts">{}</a></aside><article class="prose">{}{}</article></section>'.format(t['guideTitle'], t['guideSub'], t['step2'], t['step3'], t['loop'], t['tab2'] + ' / ' + t['tab3'], 'Sound' if en else '声音', t['shortcut'], body, table)


def privacy(en, current):
    t = words(en)
    body = '<h2>Information on this website</h2><p>The current website is a static product and download site. Its source code does not include account registration, advertising trackers, analytics SDKs, or a form that uploads your personal information. The illustrative controls run in your browser and do not access local media files.</p><h2>Hosting and download requests</h2><p>Your hosting or download provider may process standard technical information such as IP address, request time, requested URL, and browser information to deliver files and protect their service. Any such handling is subject to that provider’s policies and deployment settings.</p><h2>Local interactions</h2><p>The website does not set application cookies or store preferences in local storage. The copy button writes only the selected SHA-256 checksum to your clipboard when you click it.</p><h2>Desktop app</h2><p>This notice applies to the website. The desktop app and its third-party components are separate software; consult the notices and licenses included with the app.</p>' if en else '<h2>网站本身处理的信息</h2><p>当前官网是静态产品介绍与下载网站。源码未集成账号注册、广告追踪、访问统计 SDK 或上传个人信息的表单。页面中的操作示意只在浏览器内运行，不会访问你的本地媒体文件。</p><h2>托管与下载请求</h2><p>网站托管服务商、下载服务商可能为了提供文件与保护服务，处理 IP 地址、访问时间、请求路径和浏览器信息等常规技术数据。具体处理方式取决于服务商政策与实际部署配置。</p><h2>浏览器内的操作</h2><p>网站代码不设置应用 Cookie，不在本地存储中保存偏好。只有你点击“复制校验值”时，才会将对应的 SHA-256 写入剪贴板。</p><h2>桌面客户端</h2><p>本说明仅适用于官网。桌面客户端和其第三方组件属于独立软件，请查看安装包随附的说明与许可。</p>'
    return '<section class="section page-hero"><p class="eyebrow">A CLEARER PICTURE</p><h1>{}</h1><p>{}</p></section><article class="section prose legal-copy">{}</article>'.format(t['privacyTitle'], t['privacySub'], body)


def render(en, page, current):
    t = words(en)
    base = CONFIG['site_url'].rstrip('/')
    home_link = link(current, address(en))
    dl = link(current, address(en, 'downloads'))
    features = home_link + '#features'
    alt = link(current, address(not en, page if page != '404' else 'home'))
    title = ('LumaPlayer · ' + ('Desktop video player for Windows, macOS & Linux' if en else '流光播放器官网 · Windows / macOS / Linux 下载')) if page == 'home' else ({'downloads': t['download'], 'guide': t['guide'], 'privacy': t['privacy'], '404': t['notfound']}[page] + ' | LumaPlayer')
    description = t['intro'] if page == 'home' else t.get({'downloads': 'downloadPageSub', 'guide': 'guideSub', 'privacy': 'privacySub', '404': 'notfoundSub'}[page])
    metadata = ''
    if base:
        canonical = base + '/' + current.replace('index.html', '')
        metadata += '<link rel="canonical" href="{}"><meta property="og:url" content="{}">'.format(esc(canonical), esc(canonical))
        if page != '404':
            for is_en, lang in [(False, 'zh-CN'), (True, 'en'), (False, 'x-default')]:
                metadata += '<link rel="alternate" hreflang="{}" href="{}">'.format(lang, esc(base + '/' + address(is_en, page).replace('index.html', '')))
        metadata += '<meta property="og:image" content="{}/assets/social-card.png"><meta name="twitter:image" content="{}/assets/social-card.png">'.format(esc(base), esc(base))
    for key, name in [('google', 'google-site-verification'), ('bing', 'msvalidate.01'), ('baidu', 'baidu-site-verification')]:
        if CONFIG['verification'].get(key):
            metadata += '<meta name="{}" content="{}">'.format(name, esc(CONFIG['verification'][key]))
    schema = {'@context': 'https://schema.org', '@type': 'SoftwareApplication', 'name': CONFIG['name'], 'alternateName': CONFIG['name_zh'], 'applicationCategory': 'MultimediaApplication', 'description': description, 'inLanguage': t['lang']}
    actual_os = [key for key, v in RELEASES.items() if v]
    if actual_os:
        schema['operatingSystem'] = ', '.join(actual_os)
        schema['softwareVersion'] = CONFIG['version']
    if base:
        schema['url'] = base + '/' + address(en).replace('index.html', '')
    schema_json = json.dumps(schema, ensure_ascii=False).replace('<', '\\u003c')
    if page == '404':
        body = '<section class="section page-hero error-page"><p class="eyebrow">404 / SIGNAL LOST</p><h1>{}</h1><p>{}</p><a class="button button-primary" href="{}">{} {}</a></section>'.format(t['notfound'], t['notfoundSub'], home_link, t['home'], icon('arrow'))
    else:
        body = {'home': home, 'downloads': downloads, 'guide': guide, 'privacy': privacy}[page](en, current)
    legal = ''
    if CONFIG.get('icp_number'):
        legal += '<a href="https://beian.miit.gov.cn/" rel="noopener" target="_blank">{}</a>'.format(esc(CONFIG['icp_number']))
    if CONFIG.get('public_security_number') and CONFIG.get('public_security_url'):
        legal += '<a href="{}" rel="noopener" target="_blank">{}</a>'.format(esc(CONFIG['public_security_url']), esc(CONFIG['public_security_number']))
    payload = json.dumps({'titles': [t['tabTitle1'], t['tabTitle2'], t['tabTitle3']], 'descriptions': [t['tabText1'], t['tabText2'], t['tabText3']], 'copyFail': t['copyFail']}, ensure_ascii=False).replace('<', '\\u003c')
    return '''<!doctype html><html lang="{lang}"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1"><title>{title}</title><meta name="description" content="{description}"><meta name="theme-color" content="#080f17"><meta name="color-scheme" content="dark"><meta name="robots" content="{robots}"><meta property="og:type" content="website"><meta property="og:title" content="{title}"><meta property="og:description" content="{description}"><meta property="og:locale" content="{locale}"><meta name="twitter:card" content="summary_large_image">{metadata}<link rel="icon" href="{favicon}" type="image/svg+xml"><link rel="stylesheet" href="{css}"><script type="application/ld+json">{schema}</script><script type="application/json" id="page-data">{payload}</script><script src="{js}" defer></script></head><body id="top" data-page="{page}">{icons}<a class="skip-link" href="#main">{skip}</a><header class="site-header"><div class="nav-shell"><a class="brand" href="{home_link}" aria-label="LumaPlayer {home_label}">{brand}</a><button class="menu-toggle" type="button" aria-label="{menu}" aria-controls="main-nav" aria-expanded="false"><span></span><span></span><span></span></button><nav class="main-nav" id="main-nav" aria-label="{navigation}"><a href="{features}">{product}</a><a href="{dl}"{dl_current}>{download}</a><a href="{guide_link}"{guide_current}>{guide}</a><a class="language-link" href="{alt}" lang="{alt_lang}">{globe} {alt_text}</a><a class="button nav-cta" href="{dl}">{cta} {arrow}</a></nav></div></header><main id="main">{body}</main><footer class="site-footer"><div class="section footer-main"><div><a class="brand" href="{home_link}">{brand}</a><p>{footerText}</p><span class="micro-label">PLAY. EXPLORE. REPEAT.</span></div><div class="footer-links"><span>{footerLabel}</span><a href="{dl}">{download}</a><a href="{guide_link}">{guide}</a><a href="{privacy_link}">{privacy}</a></div><a class="back-top" href="#top">{top} ↑</a></div><div class="section footer-bottom"><span>© 2026 LumaPlayer · {chineseName}</span><div>{legal}</div><span>CRAFTED FOR THE MOMENT <i></i></span></div></footer><div class="toast" role="status" aria-live="polite"></div></body></html>'''.format(
        **dict(t, page=page, title=esc(title), description=esc(description), robots='noindex,follow' if page == '404' else 'index,follow,max-image-preview:large', locale='en_US' if en else 'zh_CN',
               metadata=metadata, schema=schema_json, payload=payload, favicon=asset(current, 'favicon.svg'), css=asset(current, 'style.css'), js=asset(current, 'main.js'), icons=ICONS, body=body,
               home_link=home_link, home_label='home' if en else '首页', brand=brand(current), menu='Toggle navigation' if en else '展开导航', navigation='Main navigation' if en else '主导航', features=features, dl=dl, guide_link=link(current, address(en, 'guide')), privacy_link=link(current, address(en, 'privacy')), dl_current=' aria-current="page"' if page == 'downloads' else '', guide_current=' aria-current="page"' if page == 'guide' else '', alt=alt, alt_lang='zh-CN' if en else 'en', alt_text='中文' if en else 'EN', globe=icon('globe'), arrow=icon('arrow'), legal=legal, chineseName=esc(CONFIG['name_zh'])))


def file_hash(path):
    h = hashlib.sha256()
    with path.open('rb') as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b''):
            h.update(chunk)
    return h.hexdigest()


def https_address(value):
    parsed = urlparse(value)
    if (parsed.scheme != 'https' or not parsed.hostname or parsed.username is not None
            or parsed.password is not None or any(ch.isspace() for ch in value) or '\\' in value):
        raise ValueError('Expected an HTTPS address with a host and without credentials')
    # urllib validates nonnumeric and out-of-range ports when the port is read.
    if parsed.port == 0:
        raise ValueError('HTTPS port must be between 1 and 65535')
    return parsed


def prepare_releases(out):
    local_names = set()
    for platform in ('windows', 'macos', 'linux'):
        RELEASES[platform] = []
        for source in CONFIG['downloads'].get(platform, []):
            item = dict(source)
            filename = item['file']
            if not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9._-]*', filename) or filename.endswith('.'):
                raise ValueError('Use a simple ASCII installer filename: ' + filename)
            item['url'] = item.get('url', '')
            local_source = item.pop('source', None)
            if item['url']:
                https_address(item['url'])
                if not re.fullmatch(r'[a-fA-F0-9]{64}', item.get('sha256', '')) or type(item.get('size_bytes')) is not int or item['size_bytes'] <= 0:
                    raise ValueError('External packages require SHA-256 and size_bytes')
            else:
                if filename.lower() in local_names:
                    raise ValueError('Duplicate local installer filename: ' + filename)
                local_names.add(filename.lower())
                if not local_source:
                    raise ValueError('Missing installer source for ' + filename)
                path = Path(local_source)
                if not path.is_absolute():
                    path = ROOT / path
                if not path.is_file() or not path.stat().st_size:
                    raise ValueError('Missing installer: ' + str(path))
                package = out / 'packages' / filename
                package.parent.mkdir(exist_ok=True)
                shutil.copyfile(str(path), str(package))
                digest = file_hash(package)
                if item.get('sha256') and item['sha256'].lower() != digest:
                    raise ValueError('Installer checksum mismatch: ' + filename)
                item.update(sha256=digest, size_bytes=package.stat().st_size)
            item['sha256'] = item['sha256'].lower()
            RELEASES[platform].append(item)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--site-url', default=None, help='Override the public HTTPS origin')
    args = parser.parse_args()
    CONFIG.update(json.loads((ROOT / 'site.json').read_text(encoding='utf-8')))
    if args.site_url is not None:
        CONFIG['site_url'] = args.site_url
    if CONFIG['site_url']:
        parsed = https_address(CONFIG['site_url'])
        if parsed.path not in ('', '/') or parsed.params or parsed.query or parsed.fragment:
            raise ValueError('site_url must be a public HTTPS origin without a path or credentials')
    CACHE.mkdir(exist_ok=True)
    if CACHE.resolve() != CACHE:
        raise ValueError('Expected a local cache directory inside the website project')
    site = CACHE / 'site'
    if site.resolve() != site:
        raise ValueError('Unexpected link at ' + str(site))
    with tempfile.TemporaryDirectory(prefix='build-', dir=str(CACHE)) as temporary:
        workspace = Path(temporary)
        candidate = workspace / 'site'
        out = candidate / 'dist'
        out.mkdir(parents=True)
        generate(out)
        (candidate / '.openai').mkdir()
        shutil.copyfile(str(ROOT / '.openai' / 'hosting.json'), str(candidate / '.openai' / 'hosting.json'))
        # Keep the last good build outside temporary cleanup until replacement succeeds.
        previous = CACHE / (workspace.name + '-previous')
        if site.exists():
            site.rename(previous)
        try:
            candidate.rename(site)
        except OSError:
            if previous.exists() and not site.exists():
                previous.rename(site)
            raise
        if previous.exists():
            shutil.rmtree(str(previous))
    print('Built 8 bilingual pages + 404 in cache/site/dist.')
    for platform, items in RELEASES.items():
        print('{}: {} published package(s)'.format(platform, len(items)))


def generate(out):
    shutil.copytree(str(ROOT / 'assets'), str(out / 'assets'), copy_function=shutil.copyfile)
    prepare_releases(out)
    for en in (False, True):
        for page in ('home', 'downloads', 'guide', 'privacy'):
            path = out / address(en, page)
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(render(en, page, address(en, page)), encoding='utf-8')
    (out / '404.html').write_text(render(False, '404', '404.html'), encoding='utf-8')
    base = CONFIG['site_url'].rstrip('/')
    robots = 'User-agent: *\nAllow: /\nDisallow: /packages/\n'
    if base:
        robots += '\nSitemap: ' + base + '/sitemap.xml\n'
        urls = [base + '/' + address(en, page).replace('index.html', '') for en in (False, True) for page in ('home', 'downloads', 'guide', 'privacy')]
        (out / 'sitemap.xml').write_text('<?xml version="1.0" encoding="UTF-8"?>\n<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">' + ''.join('<url><loc>{}</loc></url>'.format(esc(url)) for url in urls) + '</urlset>\n', encoding='utf-8')
    (out / 'robots.txt').write_text(robots, encoding='utf-8')
    (out / 'downloads.json').write_text(json.dumps(RELEASES, indent=2, ensure_ascii=False), encoding='utf-8')
    (out / '_headers').write_text('/*\n  X-Content-Type-Options: nosniff\n  Referrer-Policy: strict-origin-when-cross-origin\n  X-Frame-Options: SAMEORIGIN\n  Permissions-Policy: camera=(), microphone=(), geolocation=()\n/assets/*\n  Cache-Control: public, max-age=86400\n/packages/*\n  Content-Disposition: attachment\n', encoding='utf-8')
    if not base:
        print('No site_url configured: canonical URLs and sitemap are omitted for local preview.')


if __name__ == '__main__':
    main()
